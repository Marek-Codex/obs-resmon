#include "ResMonSettingsDialog.hpp"
#include "PlexusUi.hpp"
#include "SvgIcon.hpp"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

ResMonSettingsDialog::ResMonSettingsDialog(const QJsonObject &config, QWidget *parent)
    : QDialog(parent), base_cfg_(config)
{
    setWindowTitle("Resource Monitor Settings");
    setMinimumWidth(460);
    build_ui();
    load_config(config);
    adjustSize();
}

void ResMonSettingsDialog::build_ui()
{
    const auto t = PlexusUi::tokens();
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(10);

    auto *card = new QFrame(this);
    card->setObjectName("rmSetCard");
    card->setFrameShape(QFrame::NoFrame);
    card->setAttribute(Qt::WA_StyledBackground, true);
    card->setStyleSheet(PlexusUi::cardFrameStyle("rmSetCard"));
    auto *cl = new QVBoxLayout(card);
    cl->setContentsMargins(14, 12, 14, 12);
    cl->setSpacing(8);

    auto *form = PlexusUi::make_form();

    poll_spin_ = new QSpinBox(card);
    poll_spin_->setRange(500, 5000);
    poll_spin_->setSingleStep(250);
    poll_spin_->setSuffix(" ms");
    poll_spin_->setMaximumWidth(120);

    tab_combo_ = new QComboBox(card);
    tab_combo_->addItem("Sources", "sources");
    tab_combo_->addItem("Scenes", "scenes");
    tab_combo_->addItem("Filters", "filters");
    tab_combo_->addItem("Processes", "processes");
    PlexusUi::configure_combo(tab_combo_, 180);

    show_idle_chk_ = new QCheckBox("Show idle/inactive sources under All", card);
    gpu_prof_chk_ = new QCheckBox("Enable per-source GPU timing (OBS 31+)", card);

    oversize_spin_ = new QDoubleSpinBox(card);
    oversize_spin_->setRange(1.25, 16.0);
    oversize_spin_->setSingleStep(0.25);
    oversize_spin_->setSuffix("x");
    oversize_spin_->setMaximumWidth(120);

    vram_warn_spin_ = new QDoubleSpinBox(card);
    vram_warn_spin_->setRange(8.0, 4096.0);
    vram_warn_spin_->setSingleStep(16.0);
    vram_warn_spin_->setDecimals(0);
    vram_warn_spin_->setSuffix(" MB");
    vram_warn_spin_->setMaximumWidth(120);

    filter_warn_spin_ = new QSpinBox(card);
    filter_warn_spin_->setRange(1, 32);
    filter_warn_spin_->setSuffix(" active");
    filter_warn_spin_->setMaximumWidth(120);

    browser_ram_spin_ = new QDoubleSpinBox(card);
    browser_ram_spin_->setRange(64.0, 16384.0);
    browser_ram_spin_->setSingleStep(64.0);
    browser_ram_spin_->setDecimals(0);
    browser_ram_spin_->setSuffix(" MB");
    browser_ram_spin_->setMaximumWidth(120);

    form->addRow("Refresh interval:", poll_spin_);
    form->addRow("Default tab:", tab_combo_);
    form->addRow("", show_idle_chk_);
    form->addRow("", gpu_prof_chk_);
    form->addRow("Oversized asset warning:", oversize_spin_);
    form->addRow("Est. VRAM warning:", vram_warn_spin_);
    form->addRow("Heavy filter stack warning:", filter_warn_spin_);
    form->addRow("Browser RAM warning:", browser_ram_spin_);

    cl->addLayout(form);
    root->addWidget(card);

    auto *tip = new QLabel("Polling pauses automatically whenever the Resource Monitor dock is hidden.", this);
    tip->setStyleSheet(PlexusUi::mutedStyle(10));
    tip->setWordWrap(true);
    root->addWidget(tip);

    auto *foot = new QHBoxLayout;
    foot->setSpacing(8);
    auto *reset_btn = new QPushButton("Reset Defaults", this);
    reset_btn->setFixedHeight(28);
    reset_btn->setStyleSheet(PlexusUi::compactActionButtonStyle());
    connect(reset_btn, &QPushButton::clicked, this, [this] {
        QJsonObject def;
        def["poll_interval_ms"] = 1000;
        def["default_tab"] = "sources";
        def["show_idle_sources"] = true;
        def["enable_gpu_profiler"] = true;
        def["oversize_ratio_warn"] = 2.5;
        def["vram_warn_mb"] = 64.0;
        def["filter_warn_count"] = 4;
        def["browser_ram_warn_mb"] = 512.0;
        load_config(def);
    });

    auto *save_btn = new QPushButton("Save", this);
    save_btn->setIcon(SvgIcon::ui_icon("check", 12, t.onAccent));
    save_btn->setIconSize(QSize(12, 12));
    save_btn->setFixedHeight(28);
    save_btn->setStyleSheet(PlexusUi::accentButtonStyle());
    connect(save_btn, &QPushButton::clicked, this, &QDialog::accept);

    auto *cancel_btn = new QPushButton("Cancel", this);
    cancel_btn->setFixedHeight(28);
    cancel_btn->setStyleSheet(PlexusUi::compactActionButtonStyle());
    connect(cancel_btn, &QPushButton::clicked, this, &QDialog::reject);

    foot->addWidget(reset_btn);
    foot->addStretch();
    foot->addWidget(save_btn);
    foot->addWidget(cancel_btn);
    root->addLayout(foot);
}

void ResMonSettingsDialog::load_config(const QJsonObject &cfg)
{
    poll_spin_->setValue(cfg["poll_interval_ms"].toInt(1000));
    const int idx = tab_combo_->findData(cfg["default_tab"].toString("sources"));
    tab_combo_->setCurrentIndex(idx >= 0 ? idx : 0);
    show_idle_chk_->setChecked(cfg["show_idle_sources"].toBool(true));
    gpu_prof_chk_->setChecked(cfg["enable_gpu_profiler"].toBool(true));
    oversize_spin_->setValue(cfg["oversize_ratio_warn"].toDouble(2.5));
    vram_warn_spin_->setValue(cfg["vram_warn_mb"].toDouble(64.0));
    filter_warn_spin_->setValue(cfg["filter_warn_count"].toInt(4));
    browser_ram_spin_->setValue(cfg["browser_ram_warn_mb"].toDouble(512.0));
}

QJsonObject ResMonSettingsDialog::result_config() const
{
    QJsonObject cfg = base_cfg_;
    cfg["poll_interval_ms"] = poll_spin_->value();
    cfg["default_tab"] = tab_combo_->currentData().toString();
    cfg["show_idle_sources"] = show_idle_chk_->isChecked();
    cfg["enable_gpu_profiler"] = gpu_prof_chk_->isChecked();
    cfg["oversize_ratio_warn"] = oversize_spin_->value();
    cfg["vram_warn_mb"] = vram_warn_spin_->value();
    cfg["filter_warn_count"] = filter_warn_spin_->value();
    cfg["browser_ram_warn_mb"] = browser_ram_spin_->value();
    return cfg;
}
