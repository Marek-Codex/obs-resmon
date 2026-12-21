#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QJsonObject>
#include <QSpinBox>

class ResMonSettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit ResMonSettingsDialog(const QJsonObject &config, QWidget *parent = nullptr);
    QJsonObject result_config() const;

private:
    void build_ui();
    void load_config(const QJsonObject &cfg);

    QSpinBox *poll_spin_ = nullptr;
    QComboBox *tab_combo_ = nullptr;
    QCheckBox *show_idle_chk_ = nullptr;
    QCheckBox *gpu_prof_chk_ = nullptr;
    QDoubleSpinBox *oversize_spin_ = nullptr;
    QDoubleSpinBox *vram_warn_spin_ = nullptr;
    QSpinBox *filter_warn_spin_ = nullptr;
    QDoubleSpinBox *browser_ram_spin_ = nullptr;
    QJsonObject base_cfg_;
};
