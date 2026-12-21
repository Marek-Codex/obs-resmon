#include "ObsCollector.hpp"
#include "ResMonDock.hpp"
#include "ResMonSettingsDialog.hpp"
#include "SvgIcon.hpp"
#include "resmon_ffi.h"

#include <obs.h>
#include <obs-frontend-api.h>
#include <obs-module.h>
#include <util/platform.h>

#include <QAction>
#include <QJsonDocument>
#include <QPointer>
#include <QTimer>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("obs-resmon", "en-US")

MODULE_EXPORT const char *obs_module_description(void)
{
    return obs_module_text("PluginDescription");
}

namespace {

ObsCollector *g_collector = nullptr;
QTimer *g_timer = nullptr;
QPointer<ResMonDock> g_dock;
QJsonObject g_config;
bool g_shutting_down = false;

void reload_config_cache()
{
    g_config = SvgIcon::parse_json_obj(resmon_get_config_json());
}

void update_timer_state()
{
    if (!g_timer) return;
    g_timer->setInterval(qBound(500, g_config["poll_interval_ms"].toInt(1000), 5000));
    const bool active = !g_shutting_down && g_dock && g_dock->isVisible() && !g_dock->is_paused();
    if (g_collector) {
        g_collector->set_profiler_active(active, g_config["enable_gpu_profiler"].toBool(true));
    }
    if (active && !g_timer->isActive()) {
        g_timer->start();
    } else if (!active && g_timer->isActive()) {
        g_timer->stop();
    }
}

void on_poll_tick()
{
    static bool in_poll = false;
    if (in_poll || g_shutting_down || !g_collector || !g_dock || !g_dock->isVisible()) return;
    struct PollGuard {
        bool &flag;
        explicit PollGuard(bool &f) : flag(f) { flag = true; }
        ~PollGuard() { flag = false; }
    } guard(in_poll);
    const QJsonObject snap = g_collector->collect_snapshot();
    const QString payload = QString::fromUtf8(QJsonDocument(snap).toJson(QJsonDocument::Compact));
    const QJsonObject view = SvgIcon::parse_json_obj(resmon_push_snapshot_json(payload.toUtf8().constData()));
    if (!view.isEmpty() && view.contains("summary")) {
        g_dock->refresh_view(view);
    }
}

void open_settings()
{
    if (g_shutting_down) return;
    if (g_dock) g_dock->save_header_states(g_config);
    auto *mw = static_cast<QWidget *>(obs_frontend_get_main_window());
    ResMonSettingsDialog dlg(g_config, mw);
    if (dlg.exec() == QDialog::Accepted) {
        const QString json = QString::fromUtf8(QJsonDocument(dlg.result_config()).toJson(QJsonDocument::Compact));
        const QJsonObject res = SvgIcon::parse_json_obj(resmon_save_config_json(json.toUtf8().constData()));
        if (res["ok"].toBool()) {
            g_config = res["config"].toObject();
            if (g_dock) g_dock->apply_config(g_config);
            update_timer_state();
            on_poll_tick();
        }
    }
}

void teardown_ui()
{
    g_shutting_down = true;
    if (g_timer) {
        g_timer->stop();
        delete g_timer;
        g_timer = nullptr;
    }
    if (g_dock) {
        g_dock->save_header_states(g_config);
        const QString json = QString::fromUtf8(QJsonDocument(g_config).toJson(QJsonDocument::Compact));
        SvgIcon::take_str(resmon_save_config_json(json.toUtf8().constData()));
    }
    g_dock = nullptr;
    if (g_collector) {
        g_collector->set_profiler_active(false, false);
        delete g_collector;
        g_collector = nullptr;
    }
}

void on_frontend_event(obs_frontend_event event, void *)
{
    if (event == OBS_FRONTEND_EVENT_FINISHED_LOADING) {
        auto *mw = static_cast<QWidget *>(obs_frontend_get_main_window());
        if (!mw) return;

        g_collector = new ObsCollector();
        reload_config_cache();

        g_dock = new ResMonDock(g_collector, nullptr);
        g_dock->apply_config(g_config);
        g_dock->restore_header_states(g_config);
        QObject::connect(g_dock, &ResMonDock::refresh_requested, on_poll_tick);
        QObject::connect(g_dock, &ResMonDock::settings_requested, open_settings);
        QObject::connect(g_dock, &ResMonDock::pause_toggled, [](bool) { update_timer_state(); });
        QObject::connect(g_dock, &ResMonDock::visibility_changed, [](bool vis) {
            update_timer_state();
            if (vis) on_poll_tick();
        });

        // Clean menu placement: Dock lives strictly in Docks, Settings strictly in Tools.
        obs_frontend_add_dock_by_id("obs-resmon-dock", obs_module_text("DockTitle"), g_dock);

        if (auto *set_act = static_cast<QAction *>(obs_frontend_add_tools_menu_qaction(obs_module_text("SettingsMenuItem")))) {
            QObject::connect(set_act, &QAction::triggered, open_settings);
        }

        g_timer = new QTimer(mw);
        QObject::connect(g_timer, &QTimer::timeout, on_poll_tick);
        update_timer_state();
    } else if (event == OBS_FRONTEND_EVENT_SCENE_CHANGED) {
        if (g_dock && g_dock->isVisible() && !g_dock->is_paused()) {
            on_poll_tick();
        }
    } else if (event == OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED) {
        if (g_collector) g_collector->clear_caches();
        resmon_reset_history();
        if (g_dock && g_dock->isVisible() && !g_dock->is_paused()) {
            on_poll_tick();
        }
    } else if (event == OBS_FRONTEND_EVENT_EXIT) {
        teardown_ui();
    }
}

} // namespace

bool obs_module_load(void)
{
    g_shutting_down = false;
    QString cfg_path;
    if (char *dir = obs_module_config_path("")) {
        os_mkdirs(dir);
        cfg_path = QString::fromUtf8(dir) + "config.json";
        bfree(dir);
    }
    resmon_init(cfg_path.toUtf8().constData());
    obs_frontend_add_event_callback(on_frontend_event, nullptr);
    blog(LOG_INFO, "[obs-resmon] Loaded v1.0.1 (Plexus Forge)");
    return true;
}

void obs_module_unload(void)
{
    obs_frontend_remove_event_callback(on_frontend_event, nullptr);
    teardown_ui();
    resmon_shutdown();
    blog(LOG_INFO, "[obs-resmon] Unloaded.");
}
