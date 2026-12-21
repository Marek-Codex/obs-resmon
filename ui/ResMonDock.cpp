#include "ResMonDock.hpp"
#include "ObsCollector.hpp"
#include "PlexusUi.hpp"
#include "SvgIcon.hpp"
#include "resmon_ffi.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLinearGradient>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>

namespace {

constexpr int kRoleSort = Qt::UserRole;
constexpr int kRoleUuid = Qt::UserRole + 1;
constexpr int kRoleParentUuid = Qt::UserRole + 2;
constexpr int kRoleMeterFrac = Qt::UserRole + 3;
constexpr int kRoleMeterSev = Qt::UserRole + 4;
constexpr int kRoleSpark = Qt::UserRole + 5;

QVariantList spark_list_from_json(const QJsonArray &arr)
{
    QVariantList out;
    out.reserve(arr.size());
    for (const auto &v : arr) {
        out.append(qBound(0.0, v.toDouble() / 50.0, 1.0));
    }
    return out;
}

class SortItem : public QTableWidgetItem {
public:
    explicit SortItem(const QString &text, double sort_key)
        : QTableWidgetItem(text)
    {
        setData(kRoleSort, sort_key);
    }

    bool operator<(const QTableWidgetItem &other) const override
    {
        const QVariant a = data(kRoleSort);
        const QVariant b = other.data(kRoleSort);
        if (a.isValid() && b.isValid()) {
            return a.toDouble() < b.toDouble();
        }
        return QTableWidgetItem::operator<(other);
    }
};

SortItem *num_item(const QString &text, double sort_key, const QColor &color)
{
    auto *it = new SortItem(text, sort_key);
    it->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    it->setForeground(color);
    return it;
}

QString fmt_ms(double ms)
{
    if (ms <= 0.0005) return "—";
    if (ms < 0.01) return QString("<0.01");
    return QString::number(ms, 'f', 2);
}

void restore_selection_by_data(QTableWidget *tbl, int role, const QVariant &key)
{
    if (!key.isValid()) return;
    if (key.typeId() == QMetaType::QString && key.toString().isEmpty()) return;
    for (int r = 0; r < tbl->rowCount(); ++r) {
        if (auto *it = tbl->item(r, 0); it && it->data(role) == key) {
            tbl->selectRow(r);
            return;
        }
    }
}

QTableWidget *make_table(const QStringList &headers, QWidget *parent)
{
    auto *tbl = new QTableWidget(0, headers.size(), parent);
    tbl->setHorizontalHeaderLabels(headers);
    tbl->verticalHeader()->setVisible(false);
    tbl->verticalHeader()->setDefaultSectionSize(28);
    tbl->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tbl->setSelectionBehavior(QAbstractItemView::SelectRows);
    tbl->setSelectionMode(QAbstractItemView::SingleSelection);
    tbl->setFocusPolicy(Qt::NoFocus);
    tbl->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
    tbl->setSortingEnabled(true);
    tbl->setAlternatingRowColors(false);
    tbl->setWordWrap(false);
    tbl->setStyleSheet(PlexusUi::tableStyle());
    tbl->horizontalHeader()->setHighlightSections(false);
    tbl->horizontalHeader()->setStretchLastSection(true);
    tbl->horizontalHeader()->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(tbl->horizontalHeader(), &QHeaderView::customContextMenuRequested, tbl, [tbl](const QPoint &pos) {
        QMenu menu(tbl);
        QHeaderView *hdr = tbl->horizontalHeader();
        for (int i = 0; i < hdr->count(); ++i) {
            const QString title = tbl->model()->headerData(i, Qt::Horizontal).toString();
            QAction *act = menu.addAction(title);
            act->setEnabled(i != 0);
            act->setCheckable(true);
            act->setChecked(!hdr->isSectionHidden(i));
            QObject::connect(act, &QAction::triggered, tbl, [hdr, i](bool checked) {
                hdr->setSectionHidden(i, !checked);
            });
        }
        menu.exec(hdr->mapToGlobal(pos));
    });
    return tbl;
}

} // namespace

MeterBarDelegate::MeterBarDelegate(QObject *parent)
    : QStyledItemDelegate(parent)
{
}

void MeterBarDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                             const QModelIndex &index) const
{
    const auto t = PlexusUi::tokens();
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    if (option.widget) {
        option.widget->style()->drawPrimitive(QStyle::PE_PanelItemViewItem, &option, painter, option.widget);
    }

    const double frac = qBound(0.0, index.data(kRoleMeterFrac).toDouble(), 1.0);
    const QString sev_raw = index.data(kRoleMeterSev).toString();
    const QString sev = sev_raw.isEmpty() ? QStringLiteral("Ok") : sev_raw;
    const QString text = index.data(Qt::DisplayRole).toString();

    const QRectF r = option.rect.adjusted(6, 4, -8, -4);
    const QRectF track(r.left(), r.bottom() - 3.0, r.width(), 3.0);

    // Optional pure-QPainter rolling sparkline (zero QImage allocations)
    const QVariantList spark = index.data(kRoleSpark).toList();
    if (spark.size() >= 2) {
        const QRectF srect(r.left(), r.top() + 1.0, qMax(18.0, r.width() * 0.56), r.height() - 6.0);
        QColor scol = t.dark ? QColor("#5AB8FF") : t.accent;
        if (sev == "Crit") scol = t.err;
        else if (sev == "Warn") scol = t.warn;

        QPainterPath line;
        const int n = spark.size();
        for (int i = 0; i < n; ++i) {
            const qreal px = srect.left() + (srect.width() * i) / (n - 1);
            const qreal py = srect.bottom() - spark[i].toDouble() * srect.height();
            if (i == 0) line.moveTo(px, py);
            else line.lineTo(px, py);
        }
        QPainterPath fill_area = line;
        fill_area.lineTo(srect.right(), srect.bottom());
        fill_area.lineTo(srect.left(), srect.bottom());
        fill_area.closeSubpath();

        QColor fill_col = scol;
        fill_col.setAlpha(36);
        painter->setPen(Qt::NoPen);
        painter->setBrush(fill_col);
        painter->drawPath(fill_area);

        QColor line_col = scol;
        line_col.setAlpha(170);
        painter->setPen(QPen(line_col, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(line);
    }

    painter->setPen(Qt::NoPen);
    painter->setBrush(t.dark ? QColor(255, 255, 255, 24) : QColor(0, 0, 0, 24));
    painter->drawRoundedRect(track, 1.5, 1.5);

    if (frac > 0.005) {
        const qreal fw = qMax(3.0, track.width() * frac);
        const QRectF fill(track.left(), track.top(), qMin(fw, track.width()), track.height());
        if (sev == "Crit") {
            painter->setBrush(t.err);
        } else if (sev == "Warn") {
            painter->setBrush(t.warn);
        } else {
            QLinearGradient grad(track.left(), 0.0, track.right(), 0.0);
            if (t.dark) {
                grad.setColorAt(0.0, QColor("#2A86F5"));
                grad.setColorAt(1.0, QColor("#5AB8FF"));
            } else {
                grad.setColorAt(0.0, t.accent);
                grad.setColorAt(1.0, t.accent.lighter(120));
            }
            painter->setBrush(grad);
        }
        painter->drawRoundedRect(fill, 1.5, 1.5);
    }

    QColor fg = t.text;
    if (sev == "Crit") fg = t.err;
    else if (sev == "Warn") fg = t.warn;
    else if (sev == "Idle") fg = t.muted;

    painter->setPen(fg);
    painter->setFont(option.font);
    painter->drawText(QRectF(r.left(), r.top(), r.width(), r.height() - 4.0),
                      Qt::AlignRight | Qt::AlignVCenter, text);
    painter->restore();
}

ResMonDock::ResMonDock(ObsCollector *collector, QWidget *parent)
    : QWidget(parent), collector_(collector)
{
    setObjectName("obsResMonDock");
    setMinimumSize(680, 400);
    resize(920, 560);
    build_ui();
}

void ResMonDock::build_ui()
{
    const auto t = PlexusUi::tokens();
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(8);

    // 1. Clean 2-row Header Card (never clips buttons or pipeline text!)
    auto *hdr_card = new QFrame(this);
    hdr_card->setObjectName("rmHeaderCard");
    hdr_card->setFrameShape(QFrame::NoFrame);
    hdr_card->setAttribute(Qt::WA_StyledBackground, true);
    hdr_card->setStyleSheet(PlexusUi::cardFrameStyle("rmHeaderCard"));
    auto *hv = new QVBoxLayout(hdr_card);
    hv->setContentsMargins(12, 8, 12, 8);
    hv->setSpacing(6);

    // Row 1: Pills on left, fixed-size controls on right
    auto *row1 = new QHBoxLayout;
    row1->setSpacing(8);

    ram_pill_ = new QLabel("RAM —", hdr_card);
    ram_pill_->setStyleSheet(PlexusUi::pillStyle(t.accent));
    row1->addWidget(ram_pill_);

    issues_pill_ = new QLabel("0 Issues", hdr_card);
    issues_pill_->setStyleSheet(PlexusUi::pillStyle(t.ok));
    row1->addWidget(issues_pill_);

    prof_pill_ = new QLabel("Profiler Idle", hdr_card);
    prof_pill_->setStyleSheet(PlexusUi::pillStyle(t.muted));
    row1->addWidget(prof_pill_);

    row1->addStretch(1);

    pause_btn_ = new QPushButton("Pause", hdr_card);
    pause_btn_->setIcon(SvgIcon::ui_icon("pause", 11, t.text));
    pause_btn_->setIconSize(QSize(11, 11));
    pause_btn_->setFixedHeight(24);
    pause_btn_->setMinimumWidth(72);
    pause_btn_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    pause_btn_->setStyleSheet(PlexusUi::compactActionButtonStyle());
    connect(pause_btn_, &QPushButton::clicked, this, [this] {
        paused_ = !paused_;
        pause_btn_->setText(paused_ ? "Resume" : "Pause");
        const auto tk = PlexusUi::tokens();
        pause_btn_->setIcon(SvgIcon::ui_icon(paused_ ? "play" : "pause", 11, tk.text));
        emit pause_toggled(paused_);
    });
    row1->addWidget(pause_btn_);

    auto *refresh_btn = new QPushButton(hdr_card);
    refresh_btn->setIcon(SvgIcon::ui_icon("refresh", 12, t.text));
    refresh_btn->setIconSize(QSize(12, 12));
    refresh_btn->setFixedSize(26, 24);
    refresh_btn->setToolTip("Refresh now (right-click to reset peak history)");
    refresh_btn->setContextMenuPolicy(Qt::CustomContextMenu);
    refresh_btn->setStyleSheet(PlexusUi::compactActionButtonStyle());
    connect(refresh_btn, &QPushButton::clicked, this, &ResMonDock::refresh_requested);
    connect(refresh_btn, &QPushButton::customContextMenuRequested, this, [this, refresh_btn](const QPoint &pos) {
        QMenu menu(this);
        QAction *reset_act = menu.addAction("Reset Peaks & History");
        if (menu.exec(refresh_btn->mapToGlobal(pos)) == reset_act) {
            resmon_reset_history();
            emit refresh_requested();
        }
    });
    row1->addWidget(refresh_btn);

    copy_btn_ = new QPushButton("Report", hdr_card);
    copy_btn_->setIcon(SvgIcon::ui_icon("copy", 11, t.text));
    copy_btn_->setIconSize(QSize(11, 11));
    copy_btn_->setFixedHeight(24);
    copy_btn_->setMinimumWidth(74);
    copy_btn_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    copy_btn_->setToolTip("Copy resource report to clipboard");
    copy_btn_->setStyleSheet(PlexusUi::compactActionButtonStyle());
    connect(copy_btn_, &QPushButton::clicked, this, [this] {
        const QString report = SvgIcon::take_str(resmon_copy_report_text());
        if (auto *cb = QGuiApplication::clipboard()) cb->setText(report);
        copy_btn_->setText("Copied!");
        QTimer::singleShot(1400, this, [this] {
            if (copy_btn_) copy_btn_->setText("Report");
        });
    });
    row1->addWidget(copy_btn_);

    auto *gear_btn = new QPushButton(hdr_card);
    gear_btn->setIcon(SvgIcon::ui_icon("gear", 12, t.muted));
    gear_btn->setIconSize(QSize(12, 12));
    gear_btn->setFixedSize(26, 24);
    gear_btn->setToolTip("Resource Monitor Settings");
    gear_btn->setStyleSheet(PlexusUi::compactActionButtonStyle());
    connect(gear_btn, &QPushButton::clicked, this, &ResMonDock::settings_requested);
    row1->addWidget(gear_btn);

    hv->addLayout(row1);

    // Subtle hairline divider between rows
    auto *sep = new QFrame(hdr_card);
    sep->setFrameShape(QFrame::HLine);
    sep->setFixedHeight(1);
    sep->setStyleSheet(QString("background: %1; border: none;").arg(PlexusUi::rgba(t.line, 110)));
    hv->addWidget(sep);

    // Row 2: Full-width pipeline timing readout
    pipe_lbl_ = new QLabel("Collecting OBS pipeline & per-source CPU/GPU timings...", hdr_card);
    pipe_lbl_->setStyleSheet(QString("font-size: 11px; color: %1; background: transparent; border: none;")
        .arg(PlexusUi::css(t.muted)));
    hv->addWidget(pipe_lbl_);

    root->addWidget(hdr_card);

    // 2. Main Tab Widget
    tabs_ = new QTabWidget(this);
    tabs_->setStyleSheet(PlexusUi::tabStyle());

    // === Tab 1: Sources ===
    auto *src_tab = new QWidget(tabs_);
    auto *sl = new QVBoxLayout(src_tab);
    sl->setContentsMargins(0, 6, 0, 0);
    sl->setSpacing(6);

    auto *sbar = new QHBoxLayout;
    sbar->setSpacing(6);
    search_edit_ = new QLineEdit(src_tab);
    search_edit_->setPlaceholderText("Filter sources by name, type, scene, or issue...");
    search_edit_->setClearButtonEnabled(true);
    search_edit_->setFixedHeight(25);
    connect(search_edit_, &QLineEdit::textChanged, this, [this] { populate_sources(); });
    sbar->addWidget(search_edit_, 1);

    const QList<std::pair<QString, QString>> fdefs = {
        {"all", "All"}, {"scene", "Current Scene"}, {"active", "Active"}, {"issues", "Issues"},
    };
    for (const auto &fd : fdefs) {
        auto *b = new QPushButton(fd.second, src_tab);
        b->setCheckable(true);
        b->setChecked(fd.first == source_filter_);
        b->setFixedHeight(24);
        b->setStyleSheet(PlexusUi::compactActionButtonStyle());
        connect(b, &QPushButton::clicked, this, [this, key = fd.first] {
            source_filter_ = key;
            for (auto it = filter_btns_.begin(); it != filter_btns_.end(); ++it) {
                it.value()->setChecked(it.key() == key);
            }
            populate_sources();
        });
        filter_btns_.insert(fd.first, b);
        sbar->addWidget(b);
    }
    sl->addLayout(sbar);

    sources_table_ = make_table(
        {"Source", "Type", "State", "CPU ms", "GPU ms", "Frame %", "Est. VRAM", "Flt", "Diagnostics"},
        src_tab);
    sources_table_->setItemDelegateForColumn(5, new MeterBarDelegate(sources_table_));
    sources_table_->setContextMenuPolicy(Qt::CustomContextMenu);
    sources_table_->setColumnWidth(0, 150);
    sources_table_->setColumnWidth(1, 96);
    sources_table_->setColumnWidth(2, 58);
    sources_table_->setColumnWidth(3, 70);
    sources_table_->setColumnWidth(4, 70);
    sources_table_->setColumnWidth(5, 82);
    sources_table_->setColumnWidth(6, 62);
    sources_table_->setColumnWidth(7, 40);
    connect(sources_table_, &QTableWidget::itemSelectionChanged, this, &ResMonDock::update_action_bar);
    connect(sources_table_, &QTableWidget::customContextMenuRequested, this, &ResMonDock::show_source_context_menu);
    connect(sources_table_, &QTableWidget::cellDoubleClicked, this, [this](int, int) {
        const QString u = selected_source_uuid();
        if (!u.isEmpty() && collector_) collector_->open_source_properties(u);
    });
    sl->addWidget(sources_table_, 1);

    // Bottom Task-Manager Action Bar
    auto *act_card = new QFrame(src_tab);
    act_card->setObjectName("rmActCard");
    act_card->setFrameShape(QFrame::NoFrame);
    act_card->setAttribute(Qt::WA_StyledBackground, true);
    act_card->setStyleSheet(PlexusUi::cardFrameStyle("rmActCard"));
    auto *al = new QHBoxLayout(act_card);
    al->setContentsMargins(10, 5, 10, 5);
    al->setSpacing(6);

    sel_lbl_ = new QLabel("Select a source for quick actions", act_card);
    sel_lbl_->setStyleSheet(PlexusUi::mutedStyle(11));
    al->addWidget(sel_lbl_, 1);

    act_vis_btn_ = new QPushButton("Hide / Show", act_card);
    act_vis_btn_->setIcon(SvgIcon::ui_icon("eye_off", 11, t.text));
    act_vis_btn_->setFixedHeight(24);
    act_vis_btn_->setStyleSheet(PlexusUi::compactActionButtonStyle());
    connect(act_vis_btn_, &QPushButton::clicked, this, [this] {
        const QString u = selected_source_uuid();
        if (!u.isEmpty() && collector_ && collector_->toggle_visibility_in_current_scene(u)) {
            emit refresh_requested();
        }
    });

    act_mute_btn_ = new QPushButton("Mute", act_card);
    act_mute_btn_->setIcon(SvgIcon::ui_icon("volume_off", 11, t.text));
    act_mute_btn_->setFixedHeight(24);
    act_mute_btn_->setStyleSheet(PlexusUi::compactActionButtonStyle());
    connect(act_mute_btn_, &QPushButton::clicked, this, [this] {
        const QString u = selected_source_uuid();
        if (!u.isEmpty() && collector_ && collector_->toggle_mute(u)) {
            emit refresh_requested();
        }
    });

    act_fix_btn_ = new QPushButton("Quick Fix", act_card);
    act_fix_btn_->setIcon(SvgIcon::ui_icon("wrench", 11, t.warn));
    act_fix_btn_->setFixedHeight(24);
    act_fix_btn_->setStyleSheet(PlexusUi::tintButtonStyle(t.warn));
    connect(act_fix_btn_, &QPushButton::clicked, this, [this] {
        const QString u = selected_source_uuid();
        if (!u.isEmpty() && !active_quick_fix_.isEmpty() && collector_) {
            collector_->apply_quick_fix(u, active_quick_fix_);
            emit refresh_requested();
        }
    });

    act_filters_btn_ = new QPushButton("Filters...", act_card);
    act_filters_btn_->setIcon(SvgIcon::ui_icon("filter", 11, t.text));
    act_filters_btn_->setFixedHeight(24);
    act_filters_btn_->setStyleSheet(PlexusUi::compactActionButtonStyle());
    connect(act_filters_btn_, &QPushButton::clicked, this, [this] {
        const QString u = selected_source_uuid();
        if (!u.isEmpty() && collector_) collector_->open_source_filters(u);
    });

    act_props_btn_ = new QPushButton("Properties...", act_card);
    act_props_btn_->setFixedHeight(24);
    act_props_btn_->setStyleSheet(PlexusUi::accentButtonStyle());
    connect(act_props_btn_, &QPushButton::clicked, this, [this] {
        const QString u = selected_source_uuid();
        if (!u.isEmpty() && collector_) collector_->open_source_properties(u);
    });

    al->addWidget(act_vis_btn_);
    al->addWidget(act_mute_btn_);
    al->addWidget(act_fix_btn_);
    al->addWidget(act_filters_btn_);
    al->addWidget(act_props_btn_);
    sl->addWidget(act_card);
    tabs_->addTab(src_tab, SvgIcon::ui_icon("eye", 12, t.muted), "Sources");

    // === Tab 2: Scenes ===
    auto *sc_tab = new QWidget(tabs_);
    auto *scl = new QVBoxLayout(sc_tab);
    scl->setContentsMargins(0, 6, 0, 0);
    scenes_table_ = make_table(
        {"Scene", "Status", "Src", "CPU ms", "GPU ms", "Frame %", "Est. VRAM", "Heaviest Source"},
        sc_tab);
    scenes_table_->setItemDelegateForColumn(5, new MeterBarDelegate(scenes_table_));
    scenes_table_->setColumnWidth(0, 145);
    scenes_table_->setColumnWidth(1, 62);
    scenes_table_->setColumnWidth(2, 42);
    scenes_table_->setColumnWidth(3, 70);
    scenes_table_->setColumnWidth(4, 70);
    scenes_table_->setColumnWidth(5, 82);
    scenes_table_->setColumnWidth(6, 66);
    scenes_table_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(scenes_table_, &QTableWidget::customContextMenuRequested, this, &ResMonDock::show_scene_context_menu);
    connect(scenes_table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (auto *it = scenes_table_->item(row, 0)) {
            const QString u = it->data(kRoleUuid).toString();
            if (!u.isEmpty() && collector_) {
                collector_->switch_to_scene(u);
                emit refresh_requested();
            }
        }
    });
    scl->addWidget(scenes_table_, 1);
    auto *sc_tip = new QLabel("Double-click any scene to switch to it on Program.", sc_tab);
    sc_tip->setStyleSheet(PlexusUi::mutedStyle(10));
    scl->addWidget(sc_tip);
    tabs_->addTab(sc_tab, SvgIcon::ui_icon("layers", 12, t.muted), "Scenes");

    // === Tab 3: Filters ===
    auto *fl_tab = new QWidget(tabs_);
    auto *fll = new QVBoxLayout(fl_tab);
    fll->setContentsMargins(0, 6, 0, 0);
    filters_table_ = make_table(
        {"Filter", "Type", "Parent Source", "CPU ms", "GPU ms", "Frame %", "State"},
        fl_tab);
    filters_table_->setItemDelegateForColumn(5, new MeterBarDelegate(filters_table_));
    filters_table_->setColumnWidth(0, 150);
    filters_table_->setColumnWidth(1, 108);
    filters_table_->setColumnWidth(2, 145);
    filters_table_->setColumnWidth(3, 70);
    filters_table_->setColumnWidth(4, 70);
    filters_table_->setColumnWidth(5, 82);
    filters_table_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(filters_table_, &QTableWidget::customContextMenuRequested, this, &ResMonDock::show_filter_context_menu);
    connect(filters_table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (auto *it = filters_table_->item(row, 0)) {
            const QString fu = it->data(kRoleUuid).toString();
            if (!fu.isEmpty() && collector_ && collector_->toggle_filter_enabled(fu)) {
                emit refresh_requested();
            }
        }
    });
    fll->addWidget(filters_table_, 1);
    auto *fl_tip = new QLabel("Double-click any filter row to enable or disable it instantly.", fl_tab);
    fl_tip->setStyleSheet(PlexusUi::mutedStyle(10));
    fll->addWidget(fl_tip);
    tabs_->addTab(fl_tab, SvgIcon::ui_icon("filter", 12, t.muted), "Filters");

    // === Tab 4: Processes ===
    auto *pr_tab = new QWidget(tabs_);
    auto *prl = new QVBoxLayout(pr_tab);
    prl->setContentsMargins(0, 6, 0, 0);
    procs_table_ = make_table(
        {"PID", "Process", "Role", "CPU %", "RAM", "Trend", "Thr", "Hnd", "Status"},
        pr_tab);
    procs_table_->setItemDelegateForColumn(4, new MeterBarDelegate(procs_table_));
    procs_table_->setColumnWidth(0, 54);
    procs_table_->setColumnWidth(1, 155);
    procs_table_->setColumnWidth(2, 82);
    procs_table_->setColumnWidth(3, 54);
    procs_table_->setColumnWidth(4, 92);
    procs_table_->setColumnWidth(5, 72);
    procs_table_->setColumnWidth(6, 44);
    procs_table_->setColumnWidth(7, 52);
    prl->addWidget(procs_table_, 1);
    auto *pr_tip = new QLabel("Includes obs64.exe and all live obs-browser-page.exe / child subprocesses.", pr_tab);
    pr_tip->setStyleSheet(PlexusUi::mutedStyle(10));
    prl->addWidget(pr_tip);
    tabs_->addTab(pr_tab, SvgIcon::ui_icon("cpu", 12, t.muted), "Processes");

    connect(tabs_, &QTabWidget::currentChanged, this, [this](int) {
        if (!latest_view_.isEmpty()) populate_active_tab();
    });
    root->addWidget(tabs_, 1);
    update_action_bar();
}

void ResMonDock::apply_config(const QJsonObject &cfg)
{
    cfg_ = cfg;
    const QString tab = cfg["default_tab"].toString("sources");
    if (latest_view_.isEmpty()) {
        if (tab == "scenes") tabs_->setCurrentIndex(1);
        else if (tab == "filters") tabs_->setCurrentIndex(2);
        else if (tab == "processes") tabs_->setCurrentIndex(3);
        else tabs_->setCurrentIndex(0);
    }
}

void ResMonDock::restore_header_states(const QJsonObject &cfg)
{
    auto restore = [](QTableWidget *tbl, const QString &b64) {
        if (tbl && !b64.isEmpty()) {
            tbl->horizontalHeader()->restoreState(QByteArray::fromBase64(b64.toLatin1()));
            tbl->horizontalHeader()->setStretchLastSection(true);
        }
    };
    restore(sources_table_, cfg["header_sources"].toString());
    restore(scenes_table_, cfg["header_scenes"].toString());
    restore(filters_table_, cfg["header_filters"].toString());
    restore(procs_table_, cfg["header_processes"].toString());
}

void ResMonDock::save_header_states(QJsonObject &cfg) const
{
    auto save = [](QTableWidget *tbl) -> QString {
        return tbl ? QString::fromLatin1(tbl->horizontalHeader()->saveState().toBase64()) : QString();
    };
    cfg["header_sources"] = save(sources_table_);
    cfg["header_scenes"] = save(scenes_table_);
    cfg["header_filters"] = save(filters_table_);
    cfg["header_processes"] = save(procs_table_);
}

void ResMonDock::refresh_view(const QJsonObject &view)
{
    if (view.isEmpty() || !view.contains("summary")) return;
    latest_view_ = view;
    const auto t = PlexusUi::tokens();
    const QJsonObject sum = view["summary"].toObject();

    // Header Row 2: Pipeline readout (real microsecond->ms conversion!)
    QStringList parts;
    const QJsonArray pipe = view["pipeline"].toArray();
    for (const auto &pv : pipe) {
        const QJsonObject st = pv.toObject();
        const QString lbl = st["label"].toString();
        if (lbl == "Main Tex" || lbl == "Hotkeys") continue;
        parts.append(QString("<span style='color:%1;font-weight:700;'>%2</span> %3ms")
                         .arg(PlexusUi::css(t.text), lbl)
                         .arg(st["avg_ms"].toDouble(), 0, 'f', 2));
    }
    if (parts.isEmpty()) {
        pipe_lbl_->setText("Warming up OBS profiler & per-source counters...");
    } else {
        pipe_lbl_->setText(parts.join(QString::fromUtf8("  \xc2\xb7  ")));
    }

    const double total_ram = sum["total_ram_mb"].toDouble();
    const int br_n = sum["browser_proc_count"].toInt();
    ram_pill_->setText(br_n > 0
        ? QString("RAM %1 MB (%2 CEF)").arg(total_ram, 0, 'f', 0).arg(br_n)
        : QString("RAM %1 MB").arg(total_ram, 0, 'f', 0));

    const int iss = sum["issue_count"].toInt();
    const QString overall = sum["overall"].toString("Ok");
    const QColor icol = (iss > 0) ? PlexusUi::severity_color(overall == "Ok" ? "Warn" : overall) : t.ok;
    const QString issues_sig = QString("%1|%2|%3").arg(iss > 0 ? 1 : 0).arg(overall).arg(t.dark ? 1 : 0);
    issues_pill_->setText(iss == 1 ? "1 Issue" : QString("%1 Issues").arg(iss));
    if (issues_sig != last_issues_sig_) {
        last_issues_sig_ = issues_sig;
        issues_pill_->setStyleSheet(PlexusUi::pillStyle(icol));
    }

    const bool prof_ok = sum["profiler_available"].toBool(false);
    const bool gpu_on = cfg_["enable_gpu_profiler"].toBool(true);
    const QString prof_sig = QString("%1|%2|%3").arg(prof_ok ? 1 : 0).arg(gpu_on ? 1 : 0).arg(t.dark ? 1 : 0);
    if (prof_sig != last_prof_sig_) {
        last_prof_sig_ = prof_sig;
        if (prof_ok) {
            prof_pill_->setText(gpu_on ? "CPU + GPU Live" : "CPU Live");
            prof_pill_->setStyleSheet(PlexusUi::pillStyle(t.ok));
        } else {
            prof_pill_->setText("Basic Mode");
            prof_pill_->setStyleSheet(PlexusUi::pillStyle(t.muted));
        }
    }

    populate_active_tab();
    update_action_bar();
}

void ResMonDock::populate_active_tab()
{
    switch (tabs_->currentIndex()) {
    case 0: populate_sources(); break;
    case 1: populate_scenes(); break;
    case 2: populate_filters(); break;
    case 3: populate_processes(); break;
    default: break;
    }
}

void ResMonDock::populate_sources()
{
    const auto t = PlexusUi::tokens();
    const QString keep_uuid = selected_source_uuid();
    const int vscroll = sources_table_->verticalScrollBar()->value();
    const bool show_idle = cfg_["show_idle_sources"].toBool(true);
    const QString query = search_edit_->text().trimmed().toLower();

    const QJsonArray arr = latest_view_["sources"].toArray();
    QSignalBlocker guard(sources_table_);
    sources_table_->setSortingEnabled(false);
    sources_table_->setRowCount(0);

    int row_idx = 0;
    for (const auto &v : arr) {
        const QJsonObject s = v.toObject();
        const bool is_active = s["active"].toBool() || s["showing"].toBool();
        const QString sev = s["severity"].toString("Ok");
        const bool has_issue = (sev == "Warn" || sev == "Crit");

        if (source_filter_ == "scene" && !s["in_current_scene"].toBool()) continue;
        if (source_filter_ == "active" && !is_active) continue;
        if (source_filter_ == "issues" && !has_issue) continue;
        if (source_filter_ == "all" && !show_idle && !is_active && !has_issue) continue;

        if (!query.isEmpty()) {
            const QString hay = (s["name"].toString() + " " + s["display_type"].toString() + " " +
                                 s["scenes_text"].toString() + " " + s["issues_text"].toString()).toLower();
            if (!hay.contains(query)) continue;
        }

        sources_table_->insertRow(row_idx);
        const QString uuid = s["uuid"].toString();

        const QColor scol = PlexusUi::severity_color(sev);
        auto *c0 = new SortItem(s["name"].toString(), row_idx);
        c0->setData(kRoleUuid, uuid);
        c0->setIcon(SvgIcon::dot_icon(8, scol, sev != "Idle"));
        c0->setForeground(has_issue ? scol : (is_active ? t.text : t.muted));
        QString tip = QString("%1 (%2)\nResolution: %3\nScenes: %4\nCPU: %5 ms (peak %6 ms)  |  GPU: %7 ms (peak %8 ms)")
                          .arg(s["name"].toString(),
                               s["display_type"].toString(),
                               s["res_text"].toString(),
                               s["scenes_text"].toString(),
                               fmt_ms(s["cpu_ms"].toDouble()),
                               fmt_ms(s["cpu_peak_ms"].toDouble()),
                               fmt_ms(s["gpu_ms"].toDouble()),
                               fmt_ms(s["gpu_peak_ms"].toDouble()));
        const double ain = s["async_input_fps"].toDouble();
        if (ain > 0.5) {
            tip += QString("\nAsync FPS: %1 rendered / %2 input")
                       .arg(s["async_rendered_fps"].toDouble(), 0, 'f', 1)
                       .arg(ain, 0, 'f', 1);
        }
        const QString url = s["browser_url"].toString();
        if (!url.isEmpty()) {
            tip += QString("\nURL: %1").arg(url.size() > 90 ? url.left(90) + "..." : url);
        }
        c0->setToolTip(tip);

        auto *c1 = new QTableWidgetItem(s["display_type"].toString());
        c1->setForeground(t.muted);

        auto *c2 = new QTableWidgetItem(s["state"].toString());
        c2->setForeground(s["showing"].toBool() ? t.ok : (is_active ? t.accent : t.faint));

        const double cpu_ms = s["cpu_ms"].toDouble();
        const double gpu_ms = s["gpu_ms"].toDouble();
        const double fpct = s["frame_pct"].toDouble();
        auto *c3 = num_item(fmt_ms(cpu_ms), cpu_ms, cpu_ms > 0.5 ? t.text : t.muted);
        auto *c4 = num_item(fmt_ms(gpu_ms), gpu_ms, gpu_ms > 0.5 ? t.text : t.muted);

        auto *c5 = new SortItem(fpct >= 0.05 ? QString("%1%").arg(fpct, 0, 'f', 1) : "—", fpct);
        c5->setData(kRoleMeterFrac, s["frame_norm"].toDouble());
        c5->setData(kRoleMeterSev, sev);
        c5->setData(kRoleSpark, spark_list_from_json(s["frame_history"].toArray()));

        const double vram = s["est_vram_mb"].toDouble();
        auto *c6 = num_item(vram > 0.05 ? QString("~%1 MB").arg(vram, 0, 'f', 0) : "—", vram, vram >= cfg_["vram_warn_mb"].toDouble(64.0) ? t.warn : t.muted);
        c6->setToolTip("Estimated from source resolution, format, and enabled video filter passes (not driver-reported VRAM).");

        const int ef = s["enabled_filters"].toInt();
        const int tf = s["total_filters"].toInt();
        auto *c7 = new SortItem(tf > 0 ? QString("%1/%2").arg(ef).arg(tf) : "0", ef);
        c7->setTextAlignment(Qt::AlignCenter);
        c7->setForeground(ef >= cfg_["filter_warn_count"].toInt(4) ? t.warn : t.muted);

        auto *c8 = new QTableWidgetItem(s["issues_text"].toString().isEmpty() ? "OK" : s["issues_text"].toString());
        c8->setForeground(has_issue ? scol : t.faint);

        sources_table_->setItem(row_idx, 0, c0);
        sources_table_->setItem(row_idx, 1, c1);
        sources_table_->setItem(row_idx, 2, c2);
        sources_table_->setItem(row_idx, 3, c3);
        sources_table_->setItem(row_idx, 4, c4);
        sources_table_->setItem(row_idx, 5, c5);
        sources_table_->setItem(row_idx, 6, c6);
        sources_table_->setItem(row_idx, 7, c7);
        sources_table_->setItem(row_idx, 8, c8);
        ++row_idx;
    }

    sources_table_->setSortingEnabled(true);
    restore_selection_by_data(sources_table_, kRoleUuid, keep_uuid);
    sources_table_->verticalScrollBar()->setValue(vscroll);
}

void ResMonDock::populate_scenes()
{
    const auto t = PlexusUi::tokens();
    QString keep_uuid;
    if (auto sel = scenes_table_->selectedItems(); !sel.isEmpty()) {
        if (auto *it = scenes_table_->item(sel.first()->row(), 0)) keep_uuid = it->data(kRoleUuid).toString();
    }
    const int vscroll = scenes_table_->verticalScrollBar()->value();
    const QJsonArray arr = latest_view_["scenes"].toArray();
    QSignalBlocker guard(scenes_table_);
    scenes_table_->setSortingEnabled(false);
    scenes_table_->setRowCount(arr.size());

    for (int i = 0; i < arr.size(); ++i) {
        const QJsonObject sc = arr[i].toObject();
        const QString uuid = sc["uuid"].toString();
        const QString sev = sc["severity"].toString("Idle");
        const QColor scol = PlexusUi::severity_color(sev);
        const bool cur = sc["is_current"].toBool();

        auto *c0 = new SortItem(sc["name"].toString(), i);
        c0->setData(kRoleUuid, uuid);
        c0->setIcon(SvgIcon::dot_icon(8, scol, cur || sev != "Idle"));
        c0->setForeground(cur ? t.text : t.muted);

        auto *c1 = new QTableWidgetItem(sc["status"].toString());
        c1->setForeground(cur ? t.ok : t.faint);

        auto *c2 = num_item(QString::number(sc["source_count"].toInt()), sc["source_count"].toDouble(), t.muted);

        const double cpu_ms = sc["cpu_ms"].toDouble();
        const double gpu_ms = sc["gpu_ms"].toDouble();
        const double fpct = sc["frame_pct"].toDouble();
        auto *c3 = num_item(fmt_ms(cpu_ms), cpu_ms, cpu_ms > 0.5 ? t.text : t.muted);
        auto *c4 = num_item(fmt_ms(gpu_ms), gpu_ms, gpu_ms > 0.5 ? t.text : t.muted);

        auto *c5 = new SortItem(fpct >= 0.05 ? QString("%1%").arg(fpct, 0, 'f', 1) : "—", fpct);
        c5->setData(kRoleMeterFrac, sc["frame_norm"].toDouble());
        c5->setData(kRoleMeterSev, sev);
        c5->setData(kRoleSpark, spark_list_from_json(sc["frame_history"].toArray()));

        const double vram = sc["est_vram_mb"].toDouble();
        auto *c6 = num_item(vram > 0.05 ? QString("~%1 MB").arg(vram, 0, 'f', 0) : "—", vram, t.muted);
        c6->setToolTip("Estimated from scene source resolutions and enabled video filter passes (not driver-reported VRAM).");

        auto *c7 = new QTableWidgetItem(sc["heaviest_source"].toString());
        c7->setForeground(t.muted);

        scenes_table_->setItem(i, 0, c0);
        scenes_table_->setItem(i, 1, c1);
        scenes_table_->setItem(i, 2, c2);
        scenes_table_->setItem(i, 3, c3);
        scenes_table_->setItem(i, 4, c4);
        scenes_table_->setItem(i, 5, c5);
        scenes_table_->setItem(i, 6, c6);
        scenes_table_->setItem(i, 7, c7);
    }

    scenes_table_->setSortingEnabled(true);
    restore_selection_by_data(scenes_table_, kRoleUuid, keep_uuid);
    scenes_table_->verticalScrollBar()->setValue(vscroll);
}

void ResMonDock::populate_filters()
{
    const auto t = PlexusUi::tokens();
    QString keep_uuid;
    if (auto sel = filters_table_->selectedItems(); !sel.isEmpty()) {
        if (auto *it = filters_table_->item(sel.first()->row(), 0)) keep_uuid = it->data(kRoleUuid).toString();
    }
    const int vscroll = filters_table_->verticalScrollBar()->value();
    const QJsonArray arr = latest_view_["filters"].toArray();
    QSignalBlocker guard(filters_table_);
    filters_table_->setSortingEnabled(false);
    filters_table_->setRowCount(arr.size());

    for (int i = 0; i < arr.size(); ++i) {
        const QJsonObject f = arr[i].toObject();
        const QString fu = f["uuid"].toString();
        const bool on = f["enabled"].toBool();
        const QString sev = f["severity"].toString(on ? "Ok" : "Idle");

        auto *c0 = new SortItem(f["name"].toString(), i);
        c0->setData(kRoleUuid, fu);
        c0->setData(kRoleParentUuid, f["parent_uuid"].toString());
        c0->setIcon(SvgIcon::dot_icon(8, on ? PlexusUi::severity_color(sev) : t.faint, on));
        c0->setForeground(on ? t.text : t.muted);

        auto *c1 = new QTableWidgetItem(f["display_type"].toString());
        c1->setForeground(t.muted);
        auto *c2 = new QTableWidgetItem(f["parent_name"].toString());
        c2->setForeground(f["parent_active"].toBool() ? t.text : t.faint);

        const double cpu_ms = f["cpu_ms"].toDouble();
        const double gpu_ms = f["gpu_ms"].toDouble();
        const double fpct = f["frame_pct"].toDouble();
        auto *c3 = num_item(fmt_ms(cpu_ms), cpu_ms, cpu_ms > 0.2 ? t.text : t.muted);
        auto *c4 = num_item(fmt_ms(gpu_ms), gpu_ms, gpu_ms > 0.2 ? t.text : t.muted);

        auto *c5 = new SortItem(fpct >= 0.05 ? QString("%1%").arg(fpct, 0, 'f', 1) : "—", fpct);
        c5->setData(kRoleMeterFrac, f["frame_norm"].toDouble());
        c5->setData(kRoleMeterSev, sev);
        c5->setData(kRoleSpark, spark_list_from_json(f["frame_history"].toArray()));

        auto *c6 = new QTableWidgetItem(on ? "Enabled" : "Bypassed");
        c6->setForeground(on ? t.ok : t.faint);

        filters_table_->setItem(i, 0, c0);
        filters_table_->setItem(i, 1, c1);
        filters_table_->setItem(i, 2, c2);
        filters_table_->setItem(i, 3, c3);
        filters_table_->setItem(i, 4, c4);
        filters_table_->setItem(i, 5, c5);
        filters_table_->setItem(i, 6, c6);
    }

    filters_table_->setSortingEnabled(true);
    restore_selection_by_data(filters_table_, kRoleUuid, keep_uuid);
    filters_table_->verticalScrollBar()->setValue(vscroll);
}

void ResMonDock::populate_processes()
{
    const auto t = PlexusUi::tokens();
    int keep_pid = -1;
    if (auto sel = procs_table_->selectedItems(); !sel.isEmpty()) {
        if (auto *it = procs_table_->item(sel.first()->row(), 0)) keep_pid = it->data(kRoleSort).toInt();
    }
    const int vscroll = procs_table_->verticalScrollBar()->value();
    const QJsonArray arr = latest_view_["processes"].toArray();
    QSignalBlocker guard(procs_table_);
    procs_table_->setSortingEnabled(false);
    procs_table_->setRowCount(arr.size());

    for (int i = 0; i < arr.size(); ++i) {
        const QJsonObject p = arr[i].toObject();
        const QString sev = p["severity"].toString("Ok");
        const QColor scol = PlexusUi::severity_color(sev);
        const bool has_iss = (sev == "Warn" || sev == "Crit");

        auto *c0 = num_item(QString::number(p["pid"].toInt()), p["pid"].toDouble(), t.muted);
        auto *c1 = new QTableWidgetItem(p["name"].toString());
        c1->setIcon(SvgIcon::dot_icon(8, scol, true));
        c1->setForeground(has_iss ? scol : t.text);
        auto *c2 = new QTableWidgetItem(p["role"].toString());
        c2->setForeground(t.muted);

        const double cpu = p["cpu_pct"].toDouble();
        auto *c3 = num_item(QString("%1%").arg(cpu, 0, 'f', 1), cpu, cpu >= 25.0 ? t.warn : t.text);

        const double ram = p["ram_mb"].toDouble();
        auto *c4 = new SortItem(QString("%1 MB").arg(ram, 0, 'f', 0), ram);
        c4->setData(kRoleMeterFrac, p["ram_norm"].toDouble());
        c4->setData(kRoleMeterSev, sev);

        const double slope = p["ram_slope_mb_per_min"].toDouble();
        auto *c5 = num_item(std::fabs(slope) >= 0.5 ? QString("%1 MB/m").arg(slope, 0, 'f', 1) : "Flat",
                            slope, slope >= 25.0 ? t.warn : t.muted);

        auto *c6 = num_item(QString::number(p["threads"].toInt()), p["threads"].toDouble(), t.muted);
        auto *c7 = num_item(QString::number(p["handles"].toInt()), p["handles"].toDouble(), t.muted);
        auto *c8 = new QTableWidgetItem(p["issues_text"].toString().isEmpty() ? "OK" : p["issues_text"].toString());
        c8->setForeground(has_iss ? scol : t.faint);

        procs_table_->setItem(i, 0, c0);
        procs_table_->setItem(i, 1, c1);
        procs_table_->setItem(i, 2, c2);
        procs_table_->setItem(i, 3, c3);
        procs_table_->setItem(i, 4, c4);
        procs_table_->setItem(i, 5, c5);
        procs_table_->setItem(i, 6, c6);
        procs_table_->setItem(i, 7, c7);
        procs_table_->setItem(i, 8, c8);
    }

    procs_table_->setSortingEnabled(true);
    if (keep_pid >= 0) {
        restore_selection_by_data(procs_table_, kRoleSort, static_cast<double>(keep_pid));
    }
    procs_table_->verticalScrollBar()->setValue(vscroll);
}

QString ResMonDock::selected_source_uuid() const
{
    const auto items = sources_table_->selectedItems();
    if (items.isEmpty()) return {};
    if (auto *c0 = sources_table_->item(items.first()->row(), 0)) {
        return c0->data(kRoleUuid).toString();
    }
    return {};
}

QJsonObject ResMonDock::find_source(const QString &uuid) const
{
    for (const auto &v : latest_view_["sources"].toArray()) {
        const QJsonObject o = v.toObject();
        if (o["uuid"].toString() == uuid) return o;
    }
    return {};
}

void ResMonDock::update_action_bar()
{
    const QString u = selected_source_uuid();
    const QJsonObject s = u.isEmpty() ? QJsonObject() : find_source(u);
    const bool has_sel = !s.isEmpty();

    act_vis_btn_->setEnabled(has_sel && s["in_current_scene"].toBool());
    act_mute_btn_->setEnabled(has_sel && s["has_audio"].toBool());
    act_filters_btn_->setEnabled(has_sel);
    act_props_btn_->setEnabled(has_sel);

    if (!has_sel) {
        sel_lbl_->setText("Select a source for quick actions (double-click to open Properties)");
        act_fix_btn_->setVisible(false);
        active_quick_fix_.clear();
        return;
    }

    sel_lbl_->setText(QString("<b>%1</b> (%2)").arg(s["name"].toString(), s["display_type"].toString()));
    act_mute_btn_->setText(s["muted"].toBool() ? "Unmute" : "Mute");
    act_vis_btn_->setText(s["showing"].toBool() ? "Hide" : "Show");

    active_quick_fix_ = s["quick_fix"].toString();
    const QString fix_lbl = s["quick_fix_label"].toString();
    act_fix_btn_->setVisible(!active_quick_fix_.isEmpty());
    if (!fix_lbl.isEmpty()) act_fix_btn_->setText(fix_lbl);
}

void ResMonDock::show_source_context_menu(const QPoint &pos)
{
    const QString u = selected_source_uuid();
    if (u.isEmpty() || !collector_) return;
    const QJsonObject s = find_source(u);
    if (s.isEmpty()) return;

    QMenu menu(this);
    QAction *vis_act = nullptr;
    if (s["in_current_scene"].toBool()) {
        vis_act = menu.addAction(s["showing"].toBool() ? "Hide in Current Scene" : "Show in Current Scene");
    }
    QAction *mute_act = nullptr;
    if (s["has_audio"].toBool()) {
        mute_act = menu.addAction(s["muted"].toBool() ? "Unmute Source" : "Mute Source");
    }
    QAction *fix_act = nullptr;
    const QString qf = s["quick_fix"].toString();
    if (!qf.isEmpty()) {
        menu.addSeparator();
        fix_act = menu.addAction(s["quick_fix_label"].toString());
    }
    menu.addSeparator();
    QAction *flt_act = menu.addAction("Open Filters...");
    QAction *prop_act = menu.addAction("Open Properties...");

    QAction *chosen = menu.exec(sources_table_->viewport()->mapToGlobal(pos));
    if (!chosen) return;
    if (chosen == vis_act) {
        collector_->toggle_visibility_in_current_scene(u);
        emit refresh_requested();
    } else if (chosen == mute_act) {
        collector_->toggle_mute(u);
        emit refresh_requested();
    } else if (chosen == fix_act) {
        collector_->apply_quick_fix(u, qf);
        emit refresh_requested();
    } else if (chosen == flt_act) {
        collector_->open_source_filters(u);
    } else if (chosen == prop_act) {
        collector_->open_source_properties(u);
    }
}

void ResMonDock::show_scene_context_menu(const QPoint &pos)
{
    const auto items = scenes_table_->selectedItems();
    if (items.isEmpty() || !collector_) return;
    auto *c0 = scenes_table_->item(items.first()->row(), 0);
    if (!c0) return;
    const QString u = c0->data(kRoleUuid).toString();
    if (u.isEmpty()) return;

    QMenu menu(this);
    QAction *sw_act = menu.addAction("Switch to Scene");
    if (menu.exec(scenes_table_->viewport()->mapToGlobal(pos)) == sw_act) {
        collector_->switch_to_scene(u);
        emit refresh_requested();
    }
}

void ResMonDock::show_filter_context_menu(const QPoint &pos)
{
    const auto items = filters_table_->selectedItems();
    if (items.isEmpty() || !collector_) return;
    auto *c0 = filters_table_->item(items.first()->row(), 0);
    if (!c0) return;
    const QString fu = c0->data(kRoleUuid).toString();
    const QString pu = c0->data(kRoleParentUuid).toString();
    if (fu.isEmpty()) return;

    QMenu menu(this);
    QAction *tog_act = menu.addAction("Enable / Disable Filter");
    menu.addSeparator();
    QAction *flt_act = menu.addAction("Open Parent Filters...");
    QAction *prop_act = menu.addAction("Open Parent Properties...");
    QAction *chosen = menu.exec(filters_table_->viewport()->mapToGlobal(pos));
    if (chosen == tog_act) {
        collector_->toggle_filter_enabled(fu);
        emit refresh_requested();
    } else if (chosen == flt_act && !pu.isEmpty()) {
        collector_->open_source_filters(pu);
    } else if (chosen == prop_act && !pu.isEmpty()) {
        collector_->open_source_properties(pu);
    }
}

void ResMonDock::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    emit visibility_changed(true);
}

void ResMonDock::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    emit visibility_changed(false);
}
