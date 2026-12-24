#include "MediaBin.h"
#include "AppStyle.h"
#include "SettingsKeys.h"
#include "ShaderTypes.h"
#include "ShaderThumbnail.h"
#include "UiHelpers.h"
#include <QAccessible>
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QInputDialog>
#include <QActionGroup>
#include <QMessageBox>
#include <QSettings>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <algorithm>
#include <pxs/Theme.h>
#ifdef Q_OS_MACOS
#include <QProcess>
#endif

MediaBin::MediaBin(QWidget *parent) : QWidget(parent) {
    setObjectName("libraryPanel");
    thumbnailTimer = new QTimer(this);
    thumbnailTimer->setInterval(0);
    connect(thumbnailTimer, &QTimer::timeout, this, &MediaBin::renderNextThumbnail);
    auto *left = new QVBoxLayout(this);
    left->setContentsMargins(10, 12, 10, 9);
    left->setSpacing(8);
    auto *mediaHeader = plainLabel("MEDIA BIN");
    mediaHeader->setObjectName("sectionTitle");
    left->addWidget(mediaHeader);
    search = new QLineEdit;
    search->setPlaceholderText("Filter shaders by name…");
    search->addAction(AppStyle::icon(AppStyle::Icon::Search), QLineEdit::LeadingPosition);
    search->setClearButtonEnabled(true);
    auto *typeRow = new QWidget;
    auto *filterRows = new QVBoxLayout(typeRow);
    filterRows->setContentsMargins(0, 0, 0, 0);
    filterRows->setSpacing(4);
    auto *typeLayout = new QHBoxLayout;
    auto *otherTypes = new QHBoxLayout;
    typeLayout->setSpacing(4);
    otherTypes->setSpacing(4);
    filterRows->addLayout(typeLayout);
    filterRows->addLayout(otherTypes);
    allTypes = new QPushButton("All");
    allTypes->setObjectName("allTypes");
    allTypes->setProperty("filterTab", true);
    allTypes->setCheckable(true);
    allTypes->setChecked(true);
    typeLayout->addWidget(allTypes, 1);
    connect(allTypes, &QPushButton::clicked, this, [this] {
        for (auto *tab : typeTabs) {
            const QSignalBlocker block(tab);
            tab->setChecked(true);
        }
        applyFilter();
    });
    for (const auto &info : shaderTypes()) {
        auto *tab = new QPushButton(info.filterLabel);
        tab->setProperty("filterTab", true);
        tab->setObjectName(info.objectName);
        tab->setCheckable(true);
        tab->setChecked(true);
        tab->setToolTip(info.toolTip);
        pxs::setButtonColor(tab, info.color);
        typeTabs.insert(info.type, tab);
        (info.primary ? typeLayout : otherTypes)->addWidget(tab, 1);
        connect(tab, &QPushButton::toggled, this, &MediaBin::applyFilter);
    }
    // Tags and categories share one row of matching chips
    tagButton = new QToolButton;
    tagButton->setObjectName("filterChip");
    tagButton->setText("Tag: all");
    tagButton->setToolTip("Show one of your tags: collections of shaders you make from the right-click menu");
    tagButton->setPopupMode(QToolButton::InstantPopup);
    tagButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    tagButton->setArrowType(Qt::DownArrow);
    tagButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *tagMenu = new QMenu(tagButton);
    tagButton->setMenu(tagMenu);
    connect(tagMenu, &QMenu::aboutToShow, this, [this, tagMenu] { fillTagMenu(tagMenu); });
    categoryButton = new QToolButton;
    categoryButton->setObjectName("filterChip");
    categoryButton->setCheckable(true);
    categoryButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    categoryButton->setArrowType(Qt::RightArrow);
    categoryButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *categoryPanel = new QWidget;
    categoryPanel->setObjectName("categoryPanel");
    categoryPanel->hide();
    auto *categoryLayout = new QVBoxLayout(categoryPanel);
    categorySearch = new QLineEdit;
    categorySearch->setPlaceholderText("Search categories…");
    categorySearch->setClearButtonEnabled(true);
    categoryLayout->addWidget(categorySearch);
    auto *selection = new QHBoxLayout;
    auto *selectAll = new QPushButton("Select all");
    auto *deselectAll = new QPushButton("Deselect all");
    selection->addWidget(selectAll);
    selection->addWidget(deselectAll);
    categoryLayout->addLayout(selection);
    auto *categoryScroll = new QScrollArea;
    auto *categoryRows = new QWidget;
    categoryItems = new QVBoxLayout(categoryRows);
    categoryItems->setAlignment(Qt::AlignTop);
    categoryItems->setContentsMargins(6, 3, 6, 3);
    categoryItems->setSpacing(3);
    categoryScroll->setWidget(categoryRows);
    categoryScroll->setWidgetResizable(true);
    categoryScroll->setMinimumSize(250, 88);
    categoryScroll->setMaximumHeight(150);
    categoryLayout->addWidget(categoryScroll);
    connect(categoryButton, &QToolButton::toggled, this, [=, this](bool expanded) {
        categoryButton->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
        categoryPanel->setVisible(expanded);
        if (expanded) categorySearch->setFocus();
    });
    connect(categorySearch, &QLineEdit::textChanged, this, [this](const QString &query) {
        for (auto *check : categoryChecks)
            check->setVisible(check->text().contains(query.trimmed(), Qt::CaseInsensitive));
    });
    const auto setAll = [this](bool checked) {
        uncheckedCategories.clear();
        for (auto it = categoryChecks.cbegin(); it != categoryChecks.cend(); ++it) {
            const QSignalBlocker blocker(it.value());
            it.value()->setChecked(checked);
            if (!checked) uncheckedCategories.insert(it.key());
        }
        applyFilter();
    };
    connect(selectAll, &QPushButton::clicked, this, [=] { setAll(true); });
    connect(deselectAll, &QPushButton::clicked, this, [=] { setAll(false); });
    count = plainLabel();
    count->setObjectName("quiet");
    tree = new QTreeWidget;
    tree->setObjectName("shaderTree");
    tree->setColumnCount(2);
    tree->setHeaderHidden(true);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::Fixed);
    tree->setColumnWidth(1, 66);
    tree->setRootIsDecorated(true);
    tree->setIndentation(14);
    tree->setMouseTracking(true);
    tree->setItemDelegate(AppStyle::libraryDelegate(tree));
    tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree->setMinimumWidth(315);
    auto *flatToggle = new QCheckBox("Don’t show folder hierarchy");
    flatToggle->setToolTip("Show shaders in a flat list without folder rows.");
    flatBin = QSettings().value(SettingsKeys::BinFlat, false).toBool();
    flatToggle->setChecked(flatBin);
    tree->setRootIsDecorated(!flatBin);
    connect(flatToggle, &QCheckBox::toggled, this, [this](bool enabled) {
        flatBin = enabled;
        QSettings().setValue(SettingsKeys::BinFlat, enabled);
        tree->setRootIsDecorated(!enabled);
        refresh();
    });
    auto *chipRow = new QHBoxLayout;
    chipRow->setSpacing(6);
    chipRow->addWidget(tagButton, 1);
    chipRow->addWidget(categoryButton, 1);
    for (auto *widget : QList<QWidget *>{search, typeRow}) left->addWidget(widget);
    left->addLayout(chipRow);
    left->addWidget(categoryPanel);
    auto *binOptions = new QHBoxLayout;
    binOptions->addWidget(count, 1);
    auto *binSettings = new QToolButton;
    binSettings->setText(QString::fromUtf8("⚙"));
    binSettings->setAccessibleName("Media Bin settings");
    binSettings->setToolTip("Media Bin settings");
    binSettings->setPopupMode(QToolButton::InstantPopup);
    auto *binMenu = new QMenu(binSettings);
    auto *option = new QWidgetAction(binMenu);
    auto *optionPanel = new QWidget;
    auto *optionLayout = new QVBoxLayout(optionPanel);
    optionLayout->setContentsMargins(12, 8, 12, 8);
    optionLayout->addWidget(flatToggle);
    option->setDefaultWidget(optionPanel);
    binMenu->addAction(option);
    binSettings->setMenu(binMenu);
    binOptions->addWidget(binSettings);
    left->addLayout(binOptions);
    emptyHint = plainLabel("No shaders yet\n\nDrop ISF files or folders here,\nor use File › Import");
    emptyHint->setObjectName("emptyHint");
    emptyHint->setAlignment(Qt::AlignCenter);
    treeStack = new QStackedWidget;
    treeStack->addWidget(tree);
    treeStack->addWidget(emptyHint);
    left->addWidget(treeStack, 1);
    auto *footer = new QWidget;
    footer->setObjectName("libraryFooter");
    auto *footerLayout = new QVBoxLayout(footer);
    footerLayout->setContentsMargins(9, 5, 9, 5);
    footerLayout->setSpacing(2);
    auto *stats = new QHBoxLayout;
    auto *diagnosticCounts = new QHBoxLayout;
    footerLayout->addLayout(stats);
    footerLayout->addLayout(diagnosticCounts);
    for (const auto &info : shaderTypes()) {
        auto *label = plainLabel();
        label->setStyleSheet("color:" + info.color.name() + "; font-size:11px; font-weight:600;");
        typeCounts.insert(info.type, label);
        (info.primary ? stats : diagnosticCounts)->addWidget(label, 1);
    }
    left->addWidget(footer);
    auto *clearBin = new QPushButton("Clear");
    clearBin->setToolTip("Remove all items from the Media Bin.");
    connect(clearBin, &QPushButton::clicked, this, [this] {
        if (!entries.isEmpty()) emit clearRequested();
    });
    auto *duplicates = new QPushButton("Find Duplicates…");
    connect(duplicates, &QPushButton::clicked, this, &MediaBin::duplicatesRequested);
    auto *checkAll = new QPushButton("Check All…");
    checkAll->setToolTip("Compile every shader in the Media Bin and move those that fail to ERR.");
    connect(checkAll, &QPushButton::clicked, this, [this] {
        if (!entries.isEmpty()) emit checkRequested(entries.keys());
    });
    auto *binActions = new QHBoxLayout;
    binActions->addWidget(checkAll, 1);
    binActions->addWidget(duplicates, 1);
    binActions->addWidget(clearBin);
    left->addLayout(binActions);

    const auto activateRow = [this](QTreeWidgetItem *item) {
        const auto modifiers = QApplication::keyboardModifiers();
        if (!item || (modifiers & (Qt::ControlModifier | Qt::ShiftModifier | Qt::MetaModifier)) ||
            QApplication::mouseButtons().testFlag(Qt::RightButton)) return;
        const auto path = item->data(0, AppStyle::PathRole).toString();
        if (path.isEmpty() || path == active) return;
        emit activationRequested(path);
    };
    connect(tree, &QTreeWidget::currentItemChanged, this, activateRow);
    connect(tree, &QTreeWidget::itemClicked, this, activateRow);
    tree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree, &QTreeWidget::customContextMenuRequested, this, &MediaBin::showContextMenu);
    // A pass over every row takes about a millisecond for 12,000 shaders: no need to wait for a pause in the typing
    connect(search, &QLineEdit::textChanged, this, [this](const QString &text) {
        appliedQuery = text.trimmed().toCaseFolded();
        applyFilter();
    });
}

void MediaBin::showContextMenu(const QPoint &position) {

    auto *item = tree->itemAt(position);
    if (!item || item->data(0, AppStyle::PathRole).toString().isEmpty()) return;
    if (!item->isSelected()) {
        const QSignalBlocker blocker(tree);
        tree->setCurrentItem(item, 0, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }
    QStringList paths;
    for (const auto *row : tree->selectedItems()) {
        const auto path = row->data(0, AppStyle::PathRole).toString();
        if (!path.isEmpty() && !row->isHidden()) paths << path;
    }
    if (paths.isEmpty()) return;

    QMenu menu(tree);
    if (std::any_of(paths.cbegin(), paths.cend(), [this](const QString &path) {
            return binType(entries.value(path)) == ISFType::Unknown;
        })) {
        menu.addAction("Repair Selected ERR…", this, [this, paths] { emit repairRequested(paths); });
        menu.addSeparator();
    }
    menu.addAction("Reload from Disk", this, [this, paths] { emit reloadRequested(paths); });
    menu.addAction("Check Selected", this, [this, paths] { emit checkRequested(paths); });
    menu.addSeparator();
    auto *tagMenu = menu.addMenu("Tags");
    for (const auto &tag : tags()) {
        const auto &have = tagPaths.value(tag);
        auto *action = tagMenu->addAction(tag);
        action->setCheckable(true);
        action->setChecked(std::all_of(paths.cbegin(), paths.cend(), [&](const QString &path) { return have.contains(path); }));
        connect(action, &QAction::triggered, this, [this, paths, tag](bool on) { setTag(paths, tag, on); });
    }
    if (!tagPaths.isEmpty()) tagMenu->addSeparator();
    tagMenu->addAction("New Tag…", this, [this, paths] {
        bool ok = false;
        const auto name = QInputDialog::getText(this, "New Tag", paths.size() == 1 ? "Tag this shader as:" :
                              QString("Tag these %1 shaders as:").arg(paths.size()), QLineEdit::Normal, {}, &ok);
        if (ok && !name.trimmed().isEmpty()) setTag(paths, name, true);
    });
    menu.addSeparator();
    menu.addAction("Duplicate", this, [this, paths] { emit fileActionRequested(paths, FileAction::Duplicate); });
    menu.addAction("Copy to Folder…", this, [this, paths] { emit fileActionRequested(paths, FileAction::Copy); });
    menu.addAction("Move to Folder…", this, [this, paths] { emit fileActionRequested(paths, FileAction::Move); });
#ifdef Q_OS_MACOS
    if (paths.size() == 1) {
        menu.addAction("Show in Finder", this, [this, path = paths.first()] {
            if (!QProcess::startDetached("/usr/bin/open", {"-R", path}))
                emit message("Could not show the shader in Finder.");
        });
    }
#endif
    menu.addSeparator();
    menu.addAction("Move to Trash…", this, [this, paths] { emit fileActionRequested(paths, FileAction::Trash); });
    menu.exec(tree->viewport()->mapToGlobal(position));
}

void MediaBin::setSource(const QString &path, const QByteArray &source) {
    const auto entry = entries.find(path);
    if (entry != entries.end()) entry->setSource(source);
    cache.remove(path);
    dropThumbnail(path);
    categoriesDirty = true;
    refsDirty = true;
}

// Still of a shader row, drawn by the row delegate. Only a visible row is rendered; applyFilter() asks again when it shows
void MediaBin::requestThumbnail(const QString &path) {
    const auto *item = rows.value(path);
    if (!item || item->isHidden() || thumbnails.contains(path) || thumbnailQueued.contains(path)) return;
    thumbnailQueued.insert(path);
    thumbnailQueue << path;
    thumbnailTimer->start();
}

void MediaBin::dropThumbnail(const QString &path) {
    thumbnails.remove(path); // the row keeps its old still until the new one is rendered
    requestThumbnail(path);
}

void MediaBin::renderNextThumbnail() {
    if (thumbnailQueue.isEmpty()) {
        thumbnailTimer->stop();
        return;
    }
    const QString path = thumbnailQueue.takeFirst();
    thumbnailQueued.remove(path);
    const auto entry = entries.constFind(path);
    auto *item = rows.value(path);
    if (entry == entries.cend() || !item || item->isHidden()) return;
    constexpr int stillWidth = 96; // the row shows it at 48 pixels: sharp on Retina screens
    QImage image;
    if (const auto header = entry->previewHeader()) image = ShaderThumbnail::render(entry->source, *header, path, stillWidth);
    if (image.isNull()) image = ShaderThumbnail::card(QFileInfo(path).completeBaseName(), binType(*entry), stillWidth);
    const QPixmap still = QPixmap::fromImage(image);
    thumbnails.insert(path, still);
    item->setData(0, AppStyle::ThumbRole, QVariant::fromValue(still));
}

void MediaBin::addFiles(const QStringList &files, const QString &group) {
    int added = 0, failed = 0;
    for (const auto &path : files) {
        const auto canonical = QFileInfo(path).canonicalFilePath();
        if (canonical.isEmpty()) { ++failed; continue; }
        if (entries.contains(canonical)) continue;
        const auto entry = ShaderEntry::read(canonical);
        if (entry) {
            entries.insert(canonical, *entry);
            entryGroups.insert(canonical, group.isEmpty() ? QFileInfo(canonical).absolutePath() : group);
            ++added;
        }
        else ++failed;
    }
    categoriesDirty = true;
    refsDirty = true;
    refresh();
    emit message(QString("Imported %1 shader(s); %2 could not be read.").arg(added).arg(failed));
}

void MediaBin::forget(const QStringList &paths) {
    const QSignalBlocker blocker(tree);
    // Rebuilding is faster than removing rows one by one when most of the list goes.
    if (paths.size() >= entries.size() / 2) {
        tree->clear();
        rows.clear();
        groups.clear();
    }
    for (const auto &path : paths) {
        pendingRestore.remove(path);
        entries.remove(path);
        delete rows.take(path);
        entryGroups.remove(path);
        previewErrors.remove(path);
        cache.remove(path);
        thumbnails.remove(path);
        if (thumbnailQueued.remove(path)) thumbnailQueue.removeAll(path);
        if (active == path) active.clear();
    }
    bool tagsLost = false;
    for (auto it = tagPaths.begin(); it != tagPaths.end();) {
        for (const auto &path : paths) it->remove(path);
        if (it->isEmpty()) { tagsLost = true; it = tagPaths.erase(it); }
        else ++it;
    }
    if (tagsLost && !tagPaths.contains(shownTagName)) shownTagName.clear();
    if (tagsLost) emit tagsChanged();
    categoriesDirty = true;
    refsDirty = true;
    refresh();
}

void MediaBin::clear() {
    cancelLoading();
    pendingRestore.clear();
    const QSignalBlocker blocker(tree);
    tree->clear();
    rows.clear();
    groups.clear();
    entries.clear();
    entryGroups.clear();
    previewErrors.clear();
    cache.clear();
    thumbnails.clear();
    thumbnailQueue.clear();
    thumbnailQueued.clear();
    active.clear();
    categoriesDirty = true;
    refsDirty = true;
    refresh();
}

QStringList MediaBin::selectedPaths() const {
    QStringList paths;
    for (const auto *row : tree->selectedItems()) {
        const auto path = row->data(0, AppStyle::PathRole).toString();
        if (!path.isEmpty() && !row->isHidden()) paths << path;
    }
    return paths;
}

// A shader read again: when its source is what the bin has, nothing changes (the entry, the rows and the ERR status stay)
void MediaBin::applyReloaded(const QString &path, ShaderEntry fresh) {
    ++reloadReport.reloaded;
    const auto old = entries.constFind(path);
    if (old == entries.cend() || old->source == fresh.source) return;
    ++reloadReport.changed;
    reloadReport.changedPaths << path;
    entries[path] = std::move(fresh);
    previewErrors.remove(path); // what the preview said was about the old source
    cache.remove(path);
    dropThumbnail(path);
    categoriesDirty = true;
    refsDirty = true;
}

void MediaBin::reload(const QStringList &paths) {
    if (loading) {
        emit message("The Media Bin is still loading its shaders. Try again in a moment.");
        return;
    }
    reloadReport = {};
    constexpr int nowLimit = 300; // more than that is read in the background
    if (paths.size() > nowLimit) {
        for (const auto &path : paths)
            if (entries.contains(path)) pendingRestore.insert(path, entryGroups.value(path));
        startLoading(); // (it resets the mode: set it after)
        if (!loading) { // nothing to read
            emit reloaded(reloadReport);
            return;
        }
        reloadingAll = true;
        return;
    }
    for (const auto &path : paths) {
        if (!entries.contains(path)) continue;
        if (auto fresh = ShaderEntry::read(path)) applyReloaded(path, std::move(*fresh));
        else ++reloadReport.missing;
    }
    if (reloadReport.changed > 0) refresh();
    emit reloaded(reloadReport);
}

QStringList MediaBin::filteredErrors() const {
    QStringList paths;
    for (const auto &entry : entries)
        if (binType(entry) == ISFType::Unknown && matches(entry)) paths << entry.path;
    return paths;
}

void MediaBin::setActive(const QString &path) {
    if (auto *previous = rows.value(active)) {
        previous->setData(0, AppStyle::ActiveRole, false);
        previous->setData(1, AppStyle::ActiveRole, false);
    }
    active = path;
    if (auto *item = rows.value(active)) {
        item->setData(0, AppStyle::ActiveRole, true);
        item->setData(1, AppStyle::ActiveRole, true);
    }
}

void MediaBin::revertCurrent() {
    const QSignalBlocker blocker(tree);
    tree->setCurrentItem(rows.value(active), 0, QItemSelectionModel::NoUpdate);
}

void MediaBin::selectFirstVisible() {
    for (QTreeWidgetItemIterator it(tree); *it; ++it) {
        auto *item = *it;
        if (!item->isHidden() && !item->data(0, AppStyle::PathRole).toString().isEmpty()) {
            tree->setCurrentItem(item);
            return;
        }
    }
}

void MediaBin::requestSelection(const QString &path) {
    if (auto *row = rows.value(path); row && !row->isHidden()) tree->setCurrentItem(row);
    else if (!row && loading && pendingRestore.contains(path)) pendingSelection = path; // when it has been read
}

void MediaBin::setPreviewError(const QString &path, const QString &status) {
    if (previewErrors.value(path) == status) return;
    // The errored shader leaves the current filter; park the keyboard cursor on the
    // row above it so Up/Down continues from this position instead of restarting.
    QTreeWidgetItem *anchor = nullptr;
    if (auto *row = rows.value(path); row && !row->isHidden() && tree->currentItem() == row)
        anchor = tree->itemAbove(row);
    previewErrors.insert(path, status);
    updateRow(path);
    applyFilter();
    if (anchor && !anchor->isHidden() && rows.value(path) && rows.value(path)->isHidden()) {
        const QSignalBlocker blocker(tree);
        tree->setCurrentItem(anchor, 0, QItemSelectionModel::NoUpdate);
    }
}

void MediaBin::applyCheckResults(const QMap<QString, QString> &errors, const QStringList &passed) {
    for (const auto &path : passed) previewErrors.remove(path);
    for (auto it = errors.cbegin(); it != errors.cend(); ++it)
        if (entries.contains(it.key())) previewErrors.insert(it.key(), it.value());
    for (const auto &path : passed) updateRow(path);
    for (auto it = errors.cbegin(); it != errors.cend(); ++it) updateRow(it.key());
    applyFilter();
}

bool MediaBin::clearPreviewError(const QString &path) {
    if (!previewErrors.remove(path)) return false;
    updateRow(path);
    applyFilter();
    return true;
}

void MediaBin::restoreSession(const QSettings &settings) {
    const auto savedEntries = settings.value(SettingsKeys::BinEntries).toMap();
    for (auto it = savedEntries.cbegin(); it != savedEntries.cend(); ++it) pendingRestore.insert(it.key(), it.value().toString());
    const auto disabledTypes = settings.value(SettingsKeys::BinDisabledTypes).toStringList();
    for (auto *tab : typeTabs) {
        const QSignalBlocker blocker(tab);
        tab->setChecked(!disabledTypes.contains(tab->objectName()));
    }
    const auto disabledCategories = settings.value(SettingsKeys::BinDisabledCategories).toStringList();
    uncheckedCategories = QSet<QString>(disabledCategories.cbegin(), disabledCategories.cend());
    const auto savedTags = settings.value(SettingsKeys::BinTags).toMap();
    tagPaths.clear();
    for (auto it = savedTags.cbegin(); it != savedTags.cend(); ++it) {
        const auto paths = it.value().toStringList();
        if (!it.key().isEmpty() && !paths.isEmpty()) tagPaths.insert(it.key(), QSet<QString>(paths.cbegin(), paths.cend()));
    }
    shownTagName = tagPaths.contains(settings.value(SettingsKeys::BinShownTag).toString())
                       ? settings.value(SettingsKeys::BinShownTag).toString() : QString();
    {
        const QSignalBlocker blocker(search);
        search->setText(settings.value(SettingsKeys::BinNameFilter).toString());
        appliedQuery = search->text().trimmed().toCaseFolded();
    }
    categoriesDirty = true;
    refresh();
    startLoading(); // the window is up at once; the shaders come in as they are read
}

MediaBin::~MediaBin() { cancelLoading(); }

void MediaBin::cancelLoading() {
    ++loadGeneration; // what the worker still posts is dropped
    if (loaderCancel) loaderCancel->store(true);
    if (loader) loader->wait();
    loader.reset();
    loaderCancel.reset();
    loading = false;
    reloadingAll = false;
    pendingSelection.clear();
}

void MediaBin::startLoading() {
    if (pendingRestore.isEmpty()) return;
    cancelLoading();
    loading = true;
    const int generation = loadGeneration;
    loaderCancel = std::make_shared<std::atomic<bool>>(false);
    const auto cancelled = loaderCancel;
    const QStringList paths = pendingRestore.keys();
    loader.reset(QThread::create([this, generation, cancelled, paths] {
        constexpr int batchSize = 1500; // a first batch quickly, then the rest
        std::vector<ShaderEntry> batch;
        QStringList missing;
        const auto post = [&] {
            if (batch.empty() && missing.isEmpty()) return;
            QMetaObject::invokeMethod(this, [this, generation, entries = std::move(batch), lost = std::move(missing)]() mutable {
                takeBatch(generation, std::move(entries), lost);
            }, Qt::QueuedConnection);
            batch = {};
            missing = {};
        };
        for (const auto &path : paths) {
            if (cancelled->load()) return;
            if (auto entry = ShaderEntry::read(path)) batch.push_back(std::move(*entry));
            else missing << path;
            if (int(batch.size() + missing.size()) >= batchSize) post();
        }
        post();
        QMetaObject::invokeMethod(this, [this, generation] { finishLoading(generation); }, Qt::QueuedConnection);
    }));
    loader->start();
}

void MediaBin::takeBatch(int generation, std::vector<ShaderEntry> batch, const QStringList &missing) {
    if (generation != loadGeneration) return; // the bin was cleared or the load restarted since
    for (auto &entry : batch) {
        const QString path = entry.path;
        const QString group = pendingRestore.take(path);
        if (reloadingAll) { // a reload: what the bin has is replaced if its source differs
            applyReloaded(path, std::move(entry));
            continue;
        }
        if (entries.contains(path)) continue; // imported by hand in the meantime
        entryGroups.insert(path, group);
        entries.insert(path, std::move(entry));
    }
    for (const auto &path : missing) {
        pendingRestore.remove(path);
        if (reloadingAll) ++reloadReport.missing; // kept as it was
    }
    if (reloadingAll) {
        if (reloadReport.changed > 0) refresh(); // nothing changed so far: nothing to rebuild
        else applyFilter(); // the "loading" count
        return;
    }
    categoriesDirty = true;
    refsDirty = true;
    refresh();
    if (!pendingSelection.isEmpty() && rows.contains(pendingSelection)) {
        const QString path = pendingSelection;
        pendingSelection.clear();
        requestSelection(path);
    }
}

void MediaBin::finishLoading(int generation) {
    if (generation != loadGeneration) return;
    if (loader) loader->wait(); // it has posted everything: it is done
    loader.reset();
    loaderCancel.reset();
    loading = false;
    pendingSelection.clear();
    pendingRestore.clear(); // what could not be read is not kept
    if (reloadingAll) {
        reloadingAll = false;
        applyFilter();
        emit reloaded(reloadReport);
        return;
    }
    categoriesDirty = true;
    refresh(); // the "loading" suffix goes, and the categories no shader has
    emit message(QString("%1 shaders loaded.").arg(entries.size()));
}

void MediaBin::saveSession(QSettings &settings) const {
    QVariantMap savedEntries;
    for (auto it = entryGroups.cbegin(); it != entryGroups.cend(); ++it) savedEntries.insert(it.key(), it.value());
    for (auto it = pendingRestore.cbegin(); it != pendingRestore.cend(); ++it) savedEntries.insert(it.key(), it.value()); // not read yet
    settings.setValue(SettingsKeys::BinEntries, savedEntries);
    QStringList disabledTypes;
    for (const auto *tab : typeTabs)
        if (!tab->isChecked()) disabledTypes << tab->objectName();
    settings.setValue(SettingsKeys::BinDisabledTypes, disabledTypes);
    settings.setValue(SettingsKeys::BinDisabledCategories, QStringList(uncheckedCategories.values()));
    settings.setValue(SettingsKeys::BinNameFilter, search->text());
    saveTags(settings);
}

void MediaBin::saveTags(QSettings &settings) const {
    QVariantMap saved;
    for (auto it = tagPaths.cbegin(); it != tagPaths.cend(); ++it) saved.insert(it.key(), QStringList(it.value().values()));
    settings.setValue(SettingsKeys::BinTags, saved);
    settings.setValue(SettingsKeys::BinShownTag, shownTagName);
}

ISFType MediaBin::binType(const ShaderEntry &entry) const {
    return previewErrors.contains(entry.path) ? ISFType::Unknown : entry.type();
}

const MediaBin::Cached &MediaBin::cached(const ShaderEntry &entry) const {
    auto found = cache.find(entry.path);
    if (found != cache.end()) return found.value();
    Cached c;
    const auto slash = entry.path.lastIndexOf('/');
    c.foldedName = entry.path.mid(slash + 1).toCaseFolded();
    const auto tags = entry.header ? ISFScanner::categories(*entry.header) : QStringList{};
    for (const auto &tag : tags) c.categoryKeys << tag.toCaseFolded();
    c.tooltip = entry.path + (entry.header ? "\n" + tags.join(", ") : QString());
    return cache.insert(entry.path, std::move(c)).value();
}

bool MediaBin::matches(const ShaderEntry &entry) const { return passes(entry, binType(entry), cached(entry)); }

bool MediaBin::passes(const ShaderEntry &entry, ISFType kind, const Cached &c) const {
    if (!typeTabs.value(kind)->isChecked()) return false;
    if (!shownTagName.isEmpty()) {
        const auto tagged = tagPaths.constFind(shownTagName);
        if (tagged != tagPaths.cend() && !tagged->contains(entry.path)) return false;
    }
    if (!uncheckedCategories.isEmpty()) {
        bool checked = false;
        if (c.categoryKeys.isEmpty()) checked = !uncheckedCategories.contains(QString());
        for (const auto &key : c.categoryKeys) checked |= !uncheckedCategories.contains(key);
        if (!checked) return false;
    }
    return appliedQuery.isEmpty() || c.foldedName.contains(appliedQuery);
}

// A preview error came or went: the row's kind, badge and tooltip, nothing else
void MediaBin::updateRow(const QString &path) {
    auto *item = rows.value(path);
    const auto entry = entries.constFind(path);
    if (!item || entry == entries.cend()) return;
    const auto kind = binType(*entry);
    item->setData(0, AppStyle::KindRole, int(kind));
    item->setData(1, AppStyle::KindRole, int(kind));
    item->setText(1, shaderTypeInfo(kind).badge);
    item->setToolTip(1, previewErrors.value(path, ISFScanner::typeToString(kind)));
}

// Which rows the filters show, and the counts of what they show. Reads what refresh() built; no row data is touched
void MediaBin::applyFilter() {
    const QSignalBlocker blockTree(tree);
    if (refsDirty) rebuildRefs();
    const auto checkedCategories = std::count_if(categoryNames.cbegin(), categoryNames.cend(), [this](const QString &name) {
        return !uncheckedCategories.contains(name.toCaseFolded());
    });
    categoryButton->setText(checkedCategories == categoryNames.size() ? "Categories: all" :
        QString("Categories: %1 of %2").arg(checkedCategories).arg(categoryNames.size()));
    tagButton->setText(shownTagName.isEmpty() ? "Tag: all" : "Tag: " + shownTagName);
    bool all = true;
    for (auto *tab : typeTabs) all &= tab->isChecked();
    allTypes->setChecked(all);
    int visible = 0;
    int shownByType[8] = {}, totalByType[8] = {};
    std::vector<int> shownByGroup(size_t(groupKeys.size()), 0);
    const bool hasErrors = !previewErrors.isEmpty();
    for (const RowRef &ref : refs) {
        const ShaderEntry &entry = *ref.entry;
        const auto kind = hasErrors && previewErrors.contains(entry.path) ? ISFType::Unknown : entry.type();
        const bool shown = passes(entry, kind, *ref.cached);
        if (ref.item->isHidden() == shown) ref.item->setHidden(!shown);
        ++totalByType[int(kind)];
        if (shown) {
            ++visible; ++shownByType[int(kind)]; ++shownByGroup[size_t(ref.group)];
            requestThumbnail(entry.path);
        }
    }
    for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
        const int index = groupKeys.indexOf(it.key());
        const int shown = index < 0 ? 0 : shownByGroup[size_t(index)];
        it.value()->setText(1, QString::number(shown));
        it.value()->setHidden(flatBin || !shown);
    }
    for (auto it = typeCounts.cbegin(); it != typeCounts.cend(); ++it) {
        const auto kind = it.key();
        const int shown = shownByType[int(kind)], total = totalByType[int(kind)];
        const auto &caption = shaderTypeInfo(kind).caption;
        it.value()->setText(QString("●  %1 %2").arg(shown == total ? QString::number(total) :
                            QString("%1/%2").arg(shown).arg(total)).arg(caption));
        it.value()->setToolTip(QString("%1 visible · %2 total").arg(shown).arg(total));
    }
    if (!active.isEmpty() && rows.contains(active) && !rows.value(active)->isHidden())
        tree->setCurrentItem(rows.value(active), 0, QItemSelectionModel::NoUpdate);
    count->setText(QString("%1 of %2 shaders").arg(visible).arg(entries.size()) +
                   (loading ? QString(" · loading %1 more…").arg(pendingRestore.size()) : QString()));
    treeStack->setCurrentWidget(entries.isEmpty() ? static_cast<QWidget *>(emptyHint) : tree);
}

void MediaBin::refresh() {
    const QSignalBlocker blockTree(tree);
    if (categoriesDirty) {
        categoriesDirty = false;
        QHash<QString, QString> byKey; // case folded -> as first written
        bool hasUncategorized = false;
        for (const auto &entry : std::as_const(entries)) {
            const auto &c = cached(entry);
            hasUncategorized |= c.categoryKeys.isEmpty();
            if (!entry.header) continue;
            for (const auto &tag : ISFScanner::categories(*entry.header)) byKey.insert(tag.toCaseFolded(), byKey.value(tag.toCaseFolded(), tag));
        }
        QStringList categories = byKey.values();
        categories.sort(Qt::CaseInsensitive);
        if (hasUncategorized) categories << QString();
        if (categoryNames != categories) {
            categoryNames = categories;
            const auto query = categorySearch->text().trimmed();
            while (auto *item = categoryItems->takeAt(0)) {
                delete item->widget();
                delete item;
            }
            categoryChecks.clear();
            for (const auto &tag : categories) {
                const auto key = tag.toCaseFolded();
                auto *check = new QCheckBox(tag.isEmpty() ? "(Uncategorized)" : tag);
                check->setChecked(!uncheckedCategories.contains(key));
                categoryItems->addWidget(check);
                check->setVisible(check->text().contains(query, Qt::CaseInsensitive));
                categoryChecks.insert(key, check);
                connect(check, &QCheckBox::toggled, this, [this, key](bool enabled) {
                    if (enabled) uncheckedCategories.remove(key);
                    else uncheckedCategories.insert(key);
                    applyFilter();
                });
            }
        }
        // A saved category may only come with a later batch: what no shader has is forgotten once all are read
        if (!loading && pendingRestore.isEmpty()) {
            const auto known = categoryChecks.keys();
            uncheckedCategories.intersect(QSet<QString>(known.cbegin(), known.cend()));
        }
    }
    bool inserted = false;
    QHash<QString, int> nameCounts;
    if (flatBin)
        for (const auto &entry : std::as_const(entries)) ++nameCounts[cached(entry).foldedName];
    for (const auto &entry : std::as_const(entries)) {
        auto *item = rows.value(entry.path);
        const auto group = entryGroups.value(entry.path);
        QTreeWidgetItem *parent = nullptr;
        if (!flatBin) {
            parent = groups.value(group);
            if (!parent) {
                parent = new QTreeWidgetItem(tree);
                parent->setFlags(parent->flags() & ~Qt::ItemIsSelectable);
                const auto label = QFileInfo(group).fileName();
                parent->setText(0, label == "examples" ? "Demo Shaders" : (label.isEmpty() ? group : label));
                parent->setData(0, AppStyle::GroupRole, true);
                parent->setData(1, AppStyle::GroupRole, true);
                parent->setToolTip(0, group);
                parent->setExpanded(true);
                groups.insert(group, parent);
            }
        }
        const auto &c = cached(entry);
        if (!item) {
            item = new QTreeWidgetItem;
            item->setText(0, QFileInfo(entry.path).fileName());
            item->setData(0, AppStyle::PathRole, entry.path);
            rows.insert(entry.path, item);
        } else if (item->parent() != parent) {
            if (auto *previous = item->parent()) previous->removeChild(item);
            else tree->takeTopLevelItem(tree->indexOfTopLevelItem(item));
        }
        if (!item->treeWidget()) {
            if (parent) parent->addChild(item);
            else tree->addTopLevelItem(item);
            inserted = true;
        }
        QString origin;
        if (flatBin && nameCounts.value(c.foldedName) > 1)
            origin = QDir::toNativeSeparators(QFileInfo(entry.path).absolutePath());
        if (item->data(0, AppStyle::OriginRole).toString() != origin) item->setData(0, AppStyle::OriginRole, origin);
        const auto kind = binType(entry);
        item->setData(0, AppStyle::KindRole, int(kind));
        item->setData(1, AppStyle::KindRole, int(kind));
        item->setText(1, shaderTypeInfo(kind).badge);
        item->setToolTip(1, previewErrors.value(entry.path, ISFScanner::typeToString(kind)));
        item->setToolTip(0, toolTipOf(entry));
    }
    if (inserted) {
        // A sort emits layoutChanged, and Qt 6.12's macOS accessibility bridge
        // crashes on it (QMacAccessibilityElement indexes an array at -1).
        // Keep accessibility off while the tree is sorted.
        const bool wasActive = QAccessible::isActive();
        if (wasActive) QAccessible::setActive(false);
        tree->sortItems(0, Qt::AscendingOrder);
        if (wasActive) QAccessible::setActive(true);
    }
    refsDirty = true; // its rows are all there now: applyFilter() builds what it walks
    applyFilter();
}

void MediaBin::rebuildRefs() {
    refsDirty = false;
    refs.clear();
    refs.reserve(size_t(entries.size()));
    groupKeys.clear();
    for (const auto &entry : std::as_const(entries)) cached(entry); // all in the cache before any address is taken
    QHash<QString, int> groupIndex;
    for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
        auto *item = rows.value(it.key());
        if (!item) continue;
        const QString &group = entryGroups.value(it.key());
        auto index = groupIndex.find(group);
        if (index == groupIndex.end()) {
            index = groupIndex.insert(group, int(groupKeys.size()));
            groupKeys << group;
        }
        refs.push_back({&it.value(), item, &cached(it.value()), index.value()});
    }
}

// ---- Tags

QString MediaBin::existingTag(const QString &name) const {
    const auto trimmed = name.simplified();
    for (auto it = tagPaths.cbegin(); it != tagPaths.cend(); ++it)
        if (it.key().compare(trimmed, Qt::CaseInsensitive) == 0) return it.key();
    return trimmed;
}

QStringList MediaBin::tags() const {
    QStringList names = tagPaths.keys();
    names.sort(Qt::CaseInsensitive);
    return names;
}

QStringList MediaBin::tagsOf(const QString &path) const {
    QStringList names;
    for (auto it = tagPaths.cbegin(); it != tagPaths.cend(); ++it)
        if (it->contains(path)) names << it.key();
    names.sort(Qt::CaseInsensitive);
    return names;
}

int MediaBin::tagCount(const QString &tag) const {
    int count = 0;
    for (const auto &path : tagPaths.value(tag)) count += entries.contains(path) || pendingRestore.contains(path);
    return count;
}

QString MediaBin::toolTipOf(const ShaderEntry &entry) const {
    const auto owned = tagsOf(entry.path);
    return cached(entry).tooltip + (owned.isEmpty() ? QString() : "\nTags: " + owned.join(", "));
}

void MediaBin::setTag(const QStringList &paths, const QString &name, bool on) {
    const auto tag = existingTag(name);
    if (tag.isEmpty() || paths.isEmpty()) return;
    if (on) {
        auto &set = tagPaths[tag];
        for (const auto &path : paths) set.insert(path);
    } else if (auto it = tagPaths.find(tag); it != tagPaths.end()) {
        for (const auto &path : paths) it->remove(path);
        if (it->isEmpty()) {
            tagPaths.erase(it);
            if (shownTagName == tag) shownTagName.clear();
        }
    }
    for (const auto &path : paths)
        if (auto *row = rows.value(path); row && entries.contains(path)) row->setToolTip(0, toolTipOf(entries.value(path)));
    applyFilter();
    emit tagsChanged();
}

void MediaBin::renameTag(const QString &from, const QString &name) {
    const auto to = existingTag(name);
    if (to.isEmpty() || !tagPaths.contains(from) || to == from) return;
    tagPaths[to].unite(tagPaths.take(from)); // onto another tag: the two become one
    if (shownTagName == from) shownTagName = to;
    for (const auto &path : tagPaths.value(to))
        if (auto *row = rows.value(path); row && entries.contains(path)) row->setToolTip(0, toolTipOf(entries.value(path)));
    applyFilter();
    emit tagsChanged();
}

void MediaBin::deleteTag(const QString &tag) {
    const auto paths = tagPaths.take(tag);
    if (paths.isEmpty() && shownTagName != tag) return;
    if (shownTagName == tag) shownTagName.clear();
    for (const auto &path : paths)
        if (auto *row = rows.value(path); row && entries.contains(path)) row->setToolTip(0, toolTipOf(entries.value(path)));
    applyFilter();
    emit tagsChanged();
}

void MediaBin::showTag(const QString &tag) {
    const auto wanted = tagPaths.contains(tag) ? tag : QString();
    if (wanted == shownTagName) return;
    shownTagName = wanted;
    applyFilter();
    emit tagsChanged();
}

// The menu of the Tag button: which tag to show, and how to rename or delete one
void MediaBin::fillTagMenu(QMenu *menu) {
    menu->clear();
    auto *choice = new QActionGroup(menu);
    auto *all = menu->addAction("All Shaders");
    all->setCheckable(true);
    all->setChecked(shownTagName.isEmpty());
    choice->addAction(all);
    connect(all, &QAction::triggered, this, [this] { showTag({}); });
    const auto names = tags();
    for (const auto &tag : names) {
        auto *action = menu->addAction(QString("%1  (%2)").arg(tag).arg(tagCount(tag)));
        action->setCheckable(true);
        action->setChecked(tag == shownTagName);
        choice->addAction(action);
        connect(action, &QAction::triggered, this, [this, tag] { showTag(tag); });
    }
    if (names.isEmpty()) {
        auto *hint = menu->addAction("No tags yet: right-click a shader, Tags, New Tag…");
        hint->setEnabled(false);
        return;
    }
    menu->addSeparator();
    auto *rename = menu->addMenu("Rename Tag");
    auto *remove = menu->addMenu("Delete Tag");
    for (const auto &tag : names) {
        connect(rename->addAction(tag), &QAction::triggered, this, [this, tag] {
            bool ok = false;
            const auto name = QInputDialog::getText(this, "Rename Tag", "New name:", QLineEdit::Normal, tag, &ok);
            if (ok && !name.trimmed().isEmpty()) renameTag(tag, name);
        });
        connect(remove->addAction(tag), &QAction::triggered, this, [this, tag] {
            if (QMessageBox::question(this, "Delete Tag", QString("Delete the tag “%1”? Its %2 shader(s) stay in the bin.")
                                          .arg(tag).arg(tagCount(tag))) == QMessageBox::Yes) deleteTag(tag);
        });
    }
}
