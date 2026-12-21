#pragma once

#include <QHash>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QTabWidget>
#include <QTableWidget>
#include <QWidget>

class ObsCollector;

class MeterBarDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    explicit MeterBarDelegate(QObject *parent = nullptr);
    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;
};

class ResMonDock : public QWidget {
    Q_OBJECT
public:
    explicit ResMonDock(ObsCollector *collector, QWidget *parent = nullptr);

    void apply_config(const QJsonObject &cfg);
    void restore_header_states(const QJsonObject &cfg);
    void save_header_states(QJsonObject &cfg) const;
    void refresh_view(const QJsonObject &view);
    bool is_paused() const { return paused_; }

signals:
    void refresh_requested();
    void settings_requested();
    void pause_toggled(bool paused);
    void visibility_changed(bool visible);

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void build_ui();
    void populate_active_tab();
    void populate_sources();
    void populate_scenes();
    void populate_filters();
    void populate_processes();
    void update_action_bar();
    QString selected_source_uuid() const;
    QJsonObject find_source(const QString &uuid) const;
    void show_source_context_menu(const QPoint &pos);
    void show_scene_context_menu(const QPoint &pos);
    void show_filter_context_menu(const QPoint &pos);

    ObsCollector *collector_ = nullptr;
    QJsonObject latest_view_;
    QJsonObject cfg_;
    bool paused_ = false;
    QString source_filter_ = "all";
    QString last_issues_sig_;
    QString last_prof_sig_;

    // Header pipeline strip
    QLabel *pipe_lbl_ = nullptr;
    QLabel *ram_pill_ = nullptr;
    QLabel *prof_pill_ = nullptr;
    QLabel *issues_pill_ = nullptr;
    QPushButton *pause_btn_ = nullptr;
    QPushButton *copy_btn_ = nullptr;

    // Tabs & tables
    QTabWidget *tabs_ = nullptr;
    QLineEdit *search_edit_ = nullptr;
    QHash<QString, QPushButton *> filter_btns_;

    QTableWidget *sources_table_ = nullptr;
    QTableWidget *scenes_table_ = nullptr;
    QTableWidget *filters_table_ = nullptr;
    QTableWidget *procs_table_ = nullptr;

    // Source action bar
    QLabel *sel_lbl_ = nullptr;
    QPushButton *act_vis_btn_ = nullptr;
    QPushButton *act_mute_btn_ = nullptr;
    QPushButton *act_fix_btn_ = nullptr;
    QPushButton *act_filters_btn_ = nullptr;
    QPushButton *act_props_btn_ = nullptr;
    QString active_quick_fix_;
};
