#include "ObsCollector.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>

#include <obs.h>
#include <obs-frontend-api.h>
#include <obs-missing-files.h>
#include <obs-properties.h>
#include <util/profiler.h>

#include <QDateTime>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

// Exact ABI match for libobs/util/source-profiler.h (OBS 31+ / OBS 33)
struct ObsSourceProfilerResult {
    uint64_t tick_avg;
    uint64_t tick_max;
    uint64_t render_avg;
    uint64_t render_max;
    uint64_t render_gpu_avg;
    uint64_t render_gpu_max;
    uint64_t render_sum;
    uint64_t render_gpu_sum;
    double async_input;
    double async_rendered;
    uint64_t async_input_best;
    uint64_t async_input_worst;
    uint64_t async_rendered_best;
    uint64_t async_rendered_worst;
};

using FnSourceProfilerEnable = void (*)(bool);
using FnSourceProfilerGpuEnable = void (*)(bool);
using FnSourceProfilerFillResult = bool (*)(obs_source_t *, ObsSourceProfilerResult *);

struct SourceProfilerApi {
    bool resolved = false;
    FnSourceProfilerEnable enable = nullptr;
    FnSourceProfilerGpuEnable gpu_enable = nullptr;
    FnSourceProfilerFillResult fill_result = nullptr;
};

SourceProfilerApi &profiler_api()
{
    static SourceProfilerApi api;
    if (!api.resolved) {
        api.resolved = true;
        if (HMODULE obs_mod = GetModuleHandleW(L"obs.dll")) {
            api.enable = reinterpret_cast<FnSourceProfilerEnable>(
                GetProcAddress(obs_mod, "source_profiler_enable"));
            api.gpu_enable = reinterpret_cast<FnSourceProfilerGpuEnable>(
                GetProcAddress(obs_mod, "source_profiler_gpu_enable"));
            api.fill_result = reinterpret_cast<FnSourceProfilerFillResult>(
                GetProcAddress(obs_mod, "source_profiler_fill_result"));
        }
    }
    return api;
}

void write_source_timing(obs_source_t *src, QJsonObject &out, bool active_prof, bool include_async = false)
{
    double tick_ms = 0.0;
    double tick_max_ms = 0.0;
    double render_cpu_ms = 0.0;
    double render_cpu_max_ms = 0.0;
    double render_gpu_ms = 0.0;
    double render_gpu_max_ms = 0.0;
    double async_in = 0.0;
    double async_ren = 0.0;

    if (active_prof && src) {
        auto &api = profiler_api();
        if (api.fill_result) {
            ObsSourceProfilerResult res = {};
            if (api.fill_result(src, &res)) {
                tick_ms = static_cast<double>(res.tick_avg) / 1e6;
                tick_max_ms = static_cast<double>(res.tick_max) / 1e6;
                render_cpu_ms = static_cast<double>(res.render_sum) / 1e6;
                render_cpu_max_ms = static_cast<double>(res.render_max) / 1e6;
                render_gpu_ms = static_cast<double>(res.render_gpu_sum) / 1e6;
                render_gpu_max_ms = static_cast<double>(res.render_gpu_max) / 1e6;
                async_in = res.async_input;
                async_ren = res.async_rendered;
            }
        }
    }

    out["tick_ms"] = tick_ms;
    out["render_cpu_ms"] = render_cpu_ms;
    out["render_gpu_ms"] = render_gpu_ms;
    if (include_async) {
        out["tick_max_ms"] = tick_max_ms;
        out["render_cpu_max_ms"] = render_cpu_max_ms;
        out["render_gpu_max_ms"] = render_gpu_max_ms;
        out["async_input_fps"] = async_in;
        out["async_rendered_fps"] = async_ren;
    }
}

unsigned long long ft_to_u64(const FILETIME &ft)
{
    return (static_cast<unsigned long long>(ft.dwHighDateTime) << 32) |
           static_cast<unsigned long long>(ft.dwLowDateTime);
}

QString safe_str(const char *s)
{
    return s ? QString::fromUtf8(s) : QString();
}

bool is_capture_id(const QString &id)
{
    return id == "game_capture" || id == "monitor_capture" || id == "window_capture";
}

bool is_browser_id(const QString &id)
{
    return id == "browser_source";
}

bool is_media_id(const QString &id)
{
    return id == "ffmpeg_source" || id == "vlc_source";
}

QString media_state_str(obs_source_t *s)
{
    switch (obs_source_media_get_state(s)) {
    case OBS_MEDIA_STATE_PLAYING: return "playing";
    case OBS_MEDIA_STATE_PAUSED: return "paused";
    case OBS_MEDIA_STATE_BUFFERING: return "buffering";
    case OBS_MEDIA_STATE_ENDED: return "ended";
    case OBS_MEDIA_STATE_ERROR: return "error";
    default: return "stopped";
    }
}

struct PipeCollectCtx {
    QJsonArray nodes;
    int depth = 0;
};

bool collect_pipe_entry(void *param, profiler_snapshot_entry_t *entry)
{
    auto *ctx = static_cast<PipeCollectCtx *>(param);
    if (!entry || ctx->depth > 6) return true;

    const QString name = safe_str(profiler_snapshot_entry_name(entry));
    if (profiler_time_entries_t *times = profiler_snapshot_entry_times(entry)) {
        // libobs stores time_delta in microseconds (usec)
        uint64_t total_us = 0;
        uint64_t total_count = 0;
        for (size_t i = 0; i < times->num; ++i) {
            total_us += times->array[i].time_delta * times->array[i].count;
            total_count += times->array[i].count;
        }
        const uint64_t max_us = profiler_snapshot_entry_max_time(entry);
        QJsonObject node;
        node["name"] = name;
        node["total_us"] = static_cast<qint64>(total_us);
        node["total_count"] = static_cast<qint64>(total_count);
        node["max_us"] = static_cast<qint64>(max_us);
        ctx->nodes.append(node);
    }

    ctx->depth++;
    profiler_snapshot_enumerate_children(entry, collect_pipe_entry, ctx);
    ctx->depth--;
    return true;
}

struct FilterEnumCtx {
    QJsonArray filters;
    bool prof_active = false;
};

void enum_filter_cb(obs_source_t *, obs_source_t *filter, void *param)
{
    if (!filter) return;
    auto *ctx = static_cast<FilterEnumCtx *>(param);
    const char *id = obs_source_get_id(filter);
    const char *dn = id ? obs_source_get_display_name(id) : nullptr;
    const uint32_t flags = obs_source_get_output_flags(filter);

    QJsonObject fo;
    fo["uuid"] = safe_str(obs_source_get_uuid(filter));
    fo["name"] = safe_str(obs_source_get_name(filter));
    fo["id"] = safe_str(id);
    fo["display_type"] = dn && *dn ? safe_str(dn) : safe_str(id);
    fo["enabled"] = obs_source_enabled(filter);
    fo["is_video"] = (flags & OBS_SOURCE_VIDEO) != 0;
    fo["is_audio"] = (flags & OBS_SOURCE_AUDIO) != 0;
    write_source_timing(filter, fo, ctx->prof_active, false);
    ctx->filters.append(fo);
}

struct SceneItemInfo {
    bool in_current = false;
    uint32_t ren_w = 0;
    uint32_t ren_h = 0;
    QStringList scenes;
};

struct SceneWalkCtx {
    QString scene_name;
    bool is_current = false;
    QHash<QString, SceneItemInfo> *src_map = nullptr;
    QSet<QString> seen_uuids;
    QJsonArray source_uuids;
};

bool scene_item_cb(obs_scene_t *, obs_sceneitem_t *item, void *param)
{
    auto *ctx = static_cast<SceneWalkCtx *>(param);
    obs_source_t *src = obs_sceneitem_get_source(item);
    if (!src) return true;

    // Recurse into OBS Groups so grouped sources inherit scene membership & rendered bounds
    if (obs_sceneitem_is_group(item)) {
        obs_sceneitem_group_enum_items(item, scene_item_cb, ctx);
        return true;
    }

    const QString uuid = safe_str(obs_source_get_uuid(src));
    if (uuid.isEmpty()) return true;

    if (!ctx->seen_uuids.contains(uuid)) {
        ctx->seen_uuids.insert(uuid);
        ctx->source_uuids.append(uuid);
    }

    SceneItemInfo &info = (*ctx->src_map)[uuid];
    if (!info.scenes.contains(ctx->scene_name)) {
        info.scenes.append(ctx->scene_name);
    }
    if (ctx->is_current) {
        info.in_current = true;
        if (obs_sceneitem_visible(item)) {
            const uint32_t w = obs_source_get_width(src);
            const uint32_t h = obs_source_get_height(src);
            uint32_t rw = w;
            uint32_t rh = h;
            const enum obs_bounds_type bt = obs_sceneitem_get_bounds_type(item);
            if (bt != OBS_BOUNDS_NONE) {
                vec2 b = {};
                obs_sceneitem_get_bounds(item, &b);
                if (b.x > 0.5f && b.y > 0.5f) {
                    if (w > 0 && h > 0 && bt != OBS_BOUNDS_STRETCH) {
                        const float sx = b.x / static_cast<float>(w);
                        const float sy = b.y / static_cast<float>(h);
                        const float s = (bt == OBS_BOUNDS_SCALE_OUTER) ? std::max(sx, sy) : std::min(sx, sy);
                        rw = static_cast<uint32_t>(std::lround(w * s));
                        rh = static_cast<uint32_t>(std::lround(h * s));
                    } else {
                        rw = static_cast<uint32_t>(std::lround(b.x));
                        rh = static_cast<uint32_t>(std::lround(b.y));
                    }
                }
            } else {
                vec2 sc = {};
                obs_sceneitem_get_scale(item, &sc);
                if (w > 0 && h > 0) {
                    rw = static_cast<uint32_t>(std::lround(std::fabs(w * sc.x)));
                    rh = static_cast<uint32_t>(std::lround(std::fabs(h * sc.y)));
                }
            }
            if (rw * rh > info.ren_w * info.ren_h) {
                info.ren_w = rw;
                info.ren_h = rh;
            }
        }
    }
    return true;
}

struct AllScenesCtx {
    QString current_uuid;
    QString preview_uuid;
    QHash<QString, SceneItemInfo> *src_map = nullptr;
    bool prof_active = false;
    QJsonArray scenes;
};

bool enum_scene_cb(void *param, obs_source_t *src)
{
    if (!src) return true;
    // OBS includes Groups inside obs_enum_scenes(); skip them here (items are walked recursively in scene_item_cb)
    if (obs_source_is_group(src)) return true;
    auto *ctx = static_cast<AllScenesCtx *>(param);
    obs_scene_t *scene = obs_scene_from_source(src);
    if (!scene) return true;

    const QString uuid = safe_str(obs_source_get_uuid(src));
    const QString name = safe_str(obs_source_get_name(src));
    const bool is_cur = (!ctx->current_uuid.isEmpty() && uuid == ctx->current_uuid);
    const bool is_prev = (!ctx->preview_uuid.isEmpty() && uuid == ctx->preview_uuid);

    SceneWalkCtx wctx;
    wctx.scene_name = name;
    wctx.is_current = is_cur;
    wctx.src_map = ctx->src_map;
    obs_scene_enum_items(scene, scene_item_cb, &wctx);

    FilterEnumCtx fctx;
    fctx.prof_active = ctx->prof_active;
    obs_source_enum_filters(src, enum_filter_cb, &fctx);

    QJsonObject sc;
    sc["uuid"] = uuid;
    sc["name"] = name;
    sc["is_current"] = is_cur;
    sc["is_preview"] = is_prev;
    sc["source_uuids"] = wctx.source_uuids;
    sc["filters"] = fctx.filters;
    write_source_timing(src, sc, ctx->prof_active, false);
    ctx->scenes.append(sc);
    return true;
}

struct AllSourcesCtx {
    QHash<QString, SceneItemInfo> *src_map = nullptr;
    QHash<QString, int> *missing_cache = nullptr;
    bool refresh_missing = false;
    bool prof_active = false;
    QJsonArray sources;
};

bool enum_source_cb(void *param, obs_source_t *src)
{
    if (!src) return true;
    auto *ctx = static_cast<AllSourcesCtx *>(param);
    const enum obs_source_type stype = obs_source_get_type(src);
    if (stype == OBS_SOURCE_TYPE_SCENE || stype == OBS_SOURCE_TYPE_FILTER || stype == OBS_SOURCE_TYPE_TRANSITION) {
        return true;
    }

    const QString uuid = safe_str(obs_source_get_uuid(src));
    const QString name = safe_str(obs_source_get_name(src));
    const char *id_c = obs_source_get_unversioned_id(src);
    if (!id_c || !*id_c) id_c = obs_source_get_id(src);
    const QString id = safe_str(id_c);
    const char *dn = id_c ? obs_source_get_display_name(id_c) : nullptr;
    const QString display_type = (dn && *dn) ? safe_str(dn) : id;

    const uint32_t flags = obs_source_get_output_flags(src);
    const bool has_video = (flags & OBS_SOURCE_VIDEO) != 0;
    const bool has_audio = (flags & OBS_SOURCE_AUDIO) != 0;

    const SceneItemInfo info = ctx->src_map->value(uuid);
    QJsonArray scenes_arr;
    for (const QString &sn : info.scenes) scenes_arr.append(sn);

    FilterEnumCtx fctx;
    fctx.prof_active = ctx->prof_active;
    obs_source_enum_filters(src, enum_filter_cb, &fctx);

    const bool browser = is_browser_id(id);
    const bool media = is_media_id(id);
    bool br_shutdown = false;
    QString br_url;
    uint32_t br_fps = 30;
    bool med_close = false;

    if (browser || media) {
        if (obs_data_t *settings = obs_source_get_settings(src)) {
            if (browser) {
                br_shutdown = obs_data_get_bool(settings, "shutdown");
                br_url = safe_str(obs_data_get_string(settings, "url"));
                const bool custom_fps = obs_data_get_bool(settings, "fps_custom");
                br_fps = custom_fps ? static_cast<uint32_t>(std::max<long long>(1, obs_data_get_int(settings, "fps"))) : 30;
            }
            if (media) {
                med_close = obs_data_get_bool(settings, "close_when_inactive");
            }
            obs_data_release(settings);
        }
    }

    int missing_count = ctx->missing_cache->value(uuid, 0);
    if (ctx->refresh_missing) {
        missing_count = 0;
        if (obs_missing_files_t *mf = obs_source_get_missing_files(src)) {
            missing_count = static_cast<int>(obs_missing_files_count(mf));
            obs_missing_files_destroy(mf);
        }
        ctx->missing_cache->insert(uuid, missing_count);
    }

    QJsonObject o;
    o["uuid"] = uuid;
    o["name"] = name;
    o["id"] = id;
    o["display_type"] = display_type;
    o["active"] = obs_source_active(src);
    o["showing"] = obs_source_showing(src);
    o["muted"] = obs_source_muted(src);
    o["width"] = static_cast<qint64>(obs_source_get_width(src));
    o["height"] = static_cast<qint64>(obs_source_get_height(src));
    o["rendered_width"] = static_cast<qint64>(info.ren_w);
    o["rendered_height"] = static_cast<qint64>(info.ren_h);
    o["in_current_scene"] = info.in_current;
    o["scenes"] = scenes_arr;
    o["filters"] = fctx.filters;
    o["has_video"] = has_video;
    o["has_audio"] = has_audio;
    o["is_browser"] = browser;
    o["browser_shutdown_hidden"] = br_shutdown;
    o["browser_url"] = br_url;
    o["browser_fps"] = static_cast<qint64>(br_fps);
    o["is_media"] = media;
    o["media_state"] = media ? media_state_str(src) : QString();
    o["media_close_inactive"] = med_close;
    o["missing_files"] = missing_count;
    o["is_capture"] = is_capture_id(id);
    write_source_timing(src, o, ctx->prof_active, true);
    ctx->sources.append(o);
    return true;
}

QString classify_process_role(DWORD pid, DWORD self_pid, const QString &name)
{
    if (pid == self_pid) return "OBS Host";
    const QString lower = name.toLower();
    if (lower.contains("browser")) return "CEF Browser";
    if (lower.contains("ffmpeg") || lower.contains("mux")) return "Muxer";
    if (lower.contains("helper")) return "Helper";
    return "Child";
}

struct ToggleVisCtx {
    QString target_uuid;
    bool toggled = false;
};

bool toggle_vis_cb(obs_scene_t *, obs_sceneitem_t *item, void *param)
{
    auto *ctx = static_cast<ToggleVisCtx *>(param);
    obs_source_t *src = obs_sceneitem_get_source(item);
    if (!src) return true;
    if (obs_sceneitem_is_group(item)) {
        obs_sceneitem_group_enum_items(item, toggle_vis_cb, ctx);
        return true;
    }
    if (safe_str(obs_source_get_uuid(src)) == ctx->target_uuid) {
        obs_sceneitem_set_visible(item, !obs_sceneitem_visible(item));
        ctx->toggled = true;
    }
    return true;
}

} // namespace

ObsCollector::ObsCollector()
{
    auto &api = profiler_api();
    profiler_available_ = (api.enable && api.fill_result);
}

ObsCollector::~ObsCollector()
{
    set_profiler_active(false, false);
}

void ObsCollector::set_profiler_active(bool enable, bool enable_gpu)
{
    if (!profiler_available_) return;
    auto &api = profiler_api();
    if (enable != profiler_enabled_) {
        api.enable(enable);
        profiler_enabled_ = enable;
    }
    const bool want_gpu = enable && enable_gpu && (api.gpu_enable != nullptr);
    if (api.gpu_enable && want_gpu != gpu_profiler_enabled_) {
        api.gpu_enable(want_gpu);
        gpu_profiler_enabled_ = want_gpu;
    }
}

QJsonArray ObsCollector::collect_pipeline()
{
    PipeCollectCtx ctx;
    if (profiler_snapshot_t *snap = profile_snapshot_create()) {
        profiler_snapshot_enumerate_roots(snap, collect_pipe_entry, &ctx);
        profile_snapshot_free(snap);
    }
    return ctx.nodes;
}

QJsonArray ObsCollector::collect_processes()
{
    QJsonArray out;
    const DWORD self_pid = GetCurrentProcessId();
    FILETIME sys_now_ft = {};
    GetSystemTimeAsFileTime(&sys_now_ft);
    const unsigned long long now_sys = ft_to_u64(sys_now_ft);
    const DWORD cpus = std::max<DWORD>(1, GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));

    struct RawProcEntry {
        DWORD pid = 0;
        DWORD ppid = 0;
        DWORD threads = 0;
        QString name;
    };
    QVector<RawProcEntry> all_entries;
    QHash<DWORD, QVector<DWORD>> children_map;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;

    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            RawProcEntry e;
            e.pid = pe.th32ProcessID;
            e.ppid = pe.th32ParentProcessID;
            e.threads = pe.cntThreads;
            e.name = QString::fromWCharArray(pe.szExeFile);
            all_entries.push_back(e);
            children_map[e.ppid].push_back(e.pid);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);

    // BFS from obs64.exe PID to collect self + all descendant subprocesses
    QSet<DWORD> tree_pids;
    QVector<DWORD> queue;
    tree_pids.insert(self_pid);
    queue.push_back(self_pid);
    for (int qi = 0; qi < queue.size(); ++qi) {
        const DWORD cur = queue[qi];
        for (DWORD ch : children_map.value(cur)) {
            if (!tree_pids.contains(ch)) {
                tree_pids.insert(ch);
                queue.push_back(ch);
            }
        }
    }

    QSet<unsigned long> alive_pids;
    for (const RawProcEntry &e : all_entries) {
        if (!tree_pids.contains(e.pid)) continue;
        alive_pids.insert(e.pid);

        double ram_mb = 0.0;
        double cpu_pct = 0.0;
        DWORD handles = 0;

        HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, e.pid);
        if (!hp) hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.pid);
        if (hp) {
            PROCESS_MEMORY_COUNTERS pmc = {};
            pmc.cb = sizeof(pmc);
            if (GetProcessMemoryInfo(hp, &pmc, sizeof(pmc))) {
                ram_mb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
            }
            GetProcessHandleCount(hp, &handles);

            FILETIME ft_c = {}, ft_e = {}, ft_k = {}, ft_u = {};
            if (GetProcessTimes(hp, &ft_c, &ft_e, &ft_k, &ft_u)) {
                const unsigned long long now_proc = ft_to_u64(ft_k) + ft_to_u64(ft_u);
                if (prev_proc_.contains(e.pid)) {
                    const ProcSample prev = prev_proc_.value(e.pid);
                    const unsigned long long d_sys = now_sys > prev.sys_time ? now_sys - prev.sys_time : 0;
                    const unsigned long long d_proc = now_proc > prev.proc_time ? now_proc - prev.proc_time : 0;
                    if (d_sys > 0) {
                        cpu_pct = std::clamp((static_cast<double>(d_proc) / (static_cast<double>(d_sys) * cpus)) * 100.0, 0.0, 100.0);
                    }
                }
                prev_proc_.insert(e.pid, ProcSample{now_sys, now_proc});
            }
            CloseHandle(hp);
        }

        QJsonObject po;
        po["pid"] = static_cast<qint64>(e.pid);
        po["parent_pid"] = static_cast<qint64>(e.ppid);
        po["name"] = e.name;
        po["role"] = classify_process_role(e.pid, self_pid, e.name);
        po["cpu_pct"] = cpu_pct;
        po["ram_mb"] = ram_mb;
        po["threads"] = static_cast<qint64>(e.threads);
        po["handles"] = static_cast<qint64>(handles);
        out.append(po);
    }

    // Prune exited PIDs
    for (auto it = prev_proc_.begin(); it != prev_proc_.end();) {
        if (!alive_pids.contains(it.key())) it = prev_proc_.erase(it);
        else ++it;
    }

    return out;
}

QJsonObject ObsCollector::collect_snapshot()
{
    obs_video_info ovi = {};
    const double target_fps = (obs_get_video_info(&ovi) && ovi.fps_den > 0)
                                  ? static_cast<double>(ovi.fps_num) / static_cast<double>(ovi.fps_den)
                                  : 60.0;

    QString cur_uuid;
    QString cur_name;
    if (obs_source_t *cur = obs_frontend_get_current_scene()) {
        cur_uuid = safe_str(obs_source_get_uuid(cur));
        cur_name = safe_str(obs_source_get_name(cur));
        obs_source_release(cur);
    }

    QString prev_uuid;
    if (obs_source_t *prev = obs_frontend_get_current_preview_scene()) {
        prev_uuid = safe_str(obs_source_get_uuid(prev));
        obs_source_release(prev);
    }

    QHash<QString, SceneItemInfo> src_map;
    AllScenesCtx sc_ctx;
    sc_ctx.current_uuid = cur_uuid;
    sc_ctx.preview_uuid = prev_uuid;
    sc_ctx.src_map = &src_map;
    sc_ctx.prof_active = profiler_enabled_;
    obs_enum_scenes(enum_scene_cb, &sc_ctx);

    const bool refresh_missing = (tick_count_ % 5 == 0);
    ++tick_count_;

    AllSourcesCtx src_ctx;
    src_ctx.src_map = &src_map;
    src_ctx.missing_cache = &missing_file_cache_;
    src_ctx.refresh_missing = refresh_missing;
    src_ctx.prof_active = profiler_enabled_;
    obs_enum_sources(enum_source_cb, &src_ctx);

    QJsonObject o;
    o["timestamp_ms"] = static_cast<qint64>(QDateTime::currentMSecsSinceEpoch());
    o["target_fps"] = target_fps;
    o["profiler_available"] = profiler_available_ && profiler_enabled_;
    o["current_scene"] = cur_name;
    o["pipeline"] = collect_pipeline();
    o["scenes"] = sc_ctx.scenes;
    o["sources"] = src_ctx.sources;
    o["processes"] = collect_processes();
    return o;
}

bool ObsCollector::toggle_visibility_in_current_scene(const QString &source_uuid)
{
    obs_source_t *cur = obs_frontend_get_current_scene();
    if (!cur) return false;
    bool ok = false;
    if (obs_scene_t *scene = obs_scene_from_source(cur)) {
        ToggleVisCtx ctx{source_uuid, false};
        obs_scene_enum_items(scene, toggle_vis_cb, &ctx);
        ok = ctx.toggled;
    }
    obs_source_release(cur);
    return ok;
}

bool ObsCollector::toggle_mute(const QString &source_uuid)
{
    obs_source_t *src = obs_get_source_by_uuid(source_uuid.toUtf8().constData());
    if (!src) return false;
    obs_source_set_muted(src, !obs_source_muted(src));
    obs_source_release(src);
    return true;
}

void ObsCollector::clear_caches()
{
    missing_file_cache_.clear();
    prev_proc_.clear();
    tick_count_ = 0;
}

bool ObsCollector::toggle_filter_enabled(const QString &filter_uuid)
{
    obs_source_t *flt = obs_get_source_by_uuid(filter_uuid.toUtf8().constData());
    if (!flt) return false;
    obs_source_set_enabled(flt, !obs_source_enabled(flt));
    obs_source_release(flt);
    return true;
}

bool ObsCollector::refresh_browser_source(const QString &source_uuid)
{
    obs_source_t *src = obs_get_source_by_uuid(source_uuid.toUtf8().constData());
    if (!src) return false;
    bool clicked = false;
    if (obs_properties_t *props = obs_source_properties(src)) {
        if (obs_property_t *p = obs_properties_get(props, "refreshnocache")) {
            clicked = obs_property_button_clicked(p, src);
        }
        obs_properties_destroy(props);
    }
    obs_source_release(src);
    return clicked;
}

bool ObsCollector::apply_quick_fix(const QString &source_uuid, const QString &fix_kind)
{
    if (fix_kind == "refresh_browser") {
        return refresh_browser_source(source_uuid);
    }
    obs_source_t *src = obs_get_source_by_uuid(source_uuid.toUtf8().constData());
    if (!src) return false;
    bool updated = false;
    if (obs_data_t *settings = obs_source_get_settings(src)) {
        if (fix_kind == "shutdown_hidden") {
            obs_data_set_bool(settings, "shutdown", true);
            obs_source_update(src, settings);
            updated = true;
        } else if (fix_kind == "close_inactive") {
            obs_data_set_bool(settings, "close_when_inactive", true);
            obs_source_update(src, settings);
            updated = true;
        }
        obs_data_release(settings);
    }
    obs_source_release(src);
    return updated;
}

void ObsCollector::open_source_properties(const QString &source_uuid)
{
    if (obs_source_t *src = obs_get_source_by_uuid(source_uuid.toUtf8().constData())) {
        obs_frontend_open_source_properties(src);
        obs_source_release(src);
    }
}

void ObsCollector::open_source_filters(const QString &source_uuid)
{
    if (obs_source_t *src = obs_get_source_by_uuid(source_uuid.toUtf8().constData())) {
        obs_frontend_open_source_filters(src);
        obs_source_release(src);
    }
}

void ObsCollector::switch_to_scene(const QString &scene_uuid)
{
    if (obs_source_t *src = obs_get_source_by_uuid(scene_uuid.toUtf8().constData())) {
        obs_frontend_set_current_scene(src);
        obs_source_release(src);
    }
}
