// The Media Bin's filters: what the list shows for each state of the type tabs, the categories, the name filter and the
// flat mode, and that the filter state and the list never disagree. Runs offscreen.
#include "MediaBin.h"
#include "AppStyle.h"
#include "SettingsKeys.h"
#include "ShaderTypes.h"
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QSettings>
#include <QFile>
#include <QLineEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <algorithm>
#include <cstdio>
#include <pxs/Theme.h>

namespace {
int failures = 0;
void check(bool ok, const char *why) {
    if (!ok) { ++failures; std::printf("FAIL mediabin: %s\n", why); }
}
void write(const QString &path, const QByteArray &bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size()) std::abort();
}
QStringList shown(QTreeWidget *tree) {
    QStringList names;
    for (QTreeWidgetItemIterator it(tree); *it; ++it)
        if (!(*it)->isHidden() && !(*it)->data(0, Qt::UserRole).toString().isEmpty()) names << (*it)->text(0);
    names.sort();
    return names;
}
}

int main(int argc, char **argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QApplication::setOrganizationName("ISFLabTest");
    QApplication::setApplicationName("MediaBinTest");
    QTemporaryDir dir;
    const QString d = QFileInfo(dir.path()).canonicalFilePath(); // paths in the bin are canonical (/private/var on macOS)
    write(d + "/a/WaveGen.fs", R"(/*{"CATEGORIES":["Noise","Generator"],"INPUTS":[]}*/ void main() {})");
    write(d + "/a/wavefx.fs", R"(/*{"CATEGORIES":["Noise"],"INPUTS":[{"NAME":"inputImage","TYPE":"image"}]}*/ void main() {})");
    write(d + "/a/Plain.fs", R"(/*{"INPUTS":[]}*/ void main() {})");
    write(d + "/b/Blur.fs", R"(/*{"CATEGORIES":["noise","Blur"],"INPUTS":[{"NAME":"inputImage","TYPE":"image"}]}*/ void main() {})");
    write(d + "/b/Plain.fs", R"(/*{"CATEGORIES":["Blur"],"INPUTS":[]}*/ void main() {})");
    write(d + "/b/NoHeader.fs", "void main() {}");

    MediaBin bin;
    bin.resize(400, 700);
    bin.show();
    bin.addFiles(shaderFiles(d), d);
    auto *tree = bin.findChild<QTreeWidget *>();
    auto *search = bin.findChild<QLineEdit *>();
    QPushButton *generators = nullptr, *filters = nullptr;
    for (auto *b : bin.findChildren<QPushButton *>()) {
        if (b->objectName() == "generatorType") generators = b;
        if (b->objectName() == "effectType") filters = b;
    }
    QCheckBox *flat = nullptr;
    QMap<QString, QCheckBox *> categories;
    for (auto *c : bin.findChildren<QCheckBox *>()) {
        if (c->text().startsWith("Don")) flat = c;
        else categories.insert(c->text().toCaseFolded(), c);
    }
    check(tree && search && generators && filters && flat, "the widgets are there");
    check(categories.size() == 3 + 1, "categories are merged without regard to case, with Uncategorized: Noise, Generator, Blur, (Uncategorized)");

    const QStringList all{"Blur.fs", "NoHeader.fs", "Plain.fs", "Plain.fs", "WaveGen.fs", "wavefx.fs"};
    check(shown(tree) == all, "every shader is shown at first");

    search->setText("WAVE");
    check(shown(tree) == QStringList({"WaveGen.fs", "wavefx.fs"}), "the name filter ignores case and applies as it is typed");
    check(bin.matches(bin.shader(d + "/a/wavefx.fs")) && !bin.matches(bin.shader(d + "/a/Plain.fs")),
          "matches() reads the filter the list shows");
    search->setText("");
    check(shown(tree) == all, "an empty filter shows everything again");

    generators->setChecked(false);
    check(shown(tree) == QStringList({"Blur.fs", "NoHeader.fs", "wavefx.fs"}), "a type tab off hides that type (the Non-ISF file stays)");
    generators->setChecked(true);

    categories.value("noise")->setChecked(false);
    check(shown(tree) == QStringList({"Blur.fs", "NoHeader.fs", "Plain.fs", "Plain.fs", "WaveGen.fs"}),
          "a category off hides the shaders that have only it (wavefx); WaveGen and Blur have another one and stay");
    categories.value("noise")->setChecked(true);

    flat->setChecked(true);
    search->setText("plain");
    check(shown(tree) == QStringList({"Plain.fs", "Plain.fs"}), "flat mode with a name filter");
    search->setText("");
    flat->setChecked(false);
    check(shown(tree) == all, "back to the hierarchy");

    // A preview error moves a shader to ERR, and out of its type
    bin.setPreviewError(d + "/a/WaveGen.fs", "Fragment shader failed");
    check(shown(tree).contains("WaveGen.fs"), "an ERR shader shows while ERR is on");
    generators->setChecked(false);
    check(shown(tree).contains("WaveGen.fs") && !shown(tree).contains("Plain.fs"), "an errored generator is no longer a generator");
    generators->setChecked(true);
    check(bin.clearPreviewError(d + "/a/WaveGen.fs"), "the error goes");

    // Rewriting a shader changes its categories (the cache follows)
    bin.setSource(d + "/a/Plain.fs", R"(/*{"CATEGORIES":["Brand New"],"INPUTS":[]}*/ void main() {})");
    bin.refresh();
    const auto boxes = bin.findChildren<QCheckBox *>();
    check(std::any_of(boxes.begin(), boxes.end(), [](QCheckBox *c) { return c->text() == "Brand New"; }),
          "a new category appears after a shader's source changes");

    // A shader with a preview error whose source changes (a repair, a save), then a filter: nothing the filter walks may be
    // stale. Meant for an AddressSanitizer build; it also checks the outcome
    search->setText("blur"); // the filter reads the cached names and categories of every row
    bin.setPreviewError(d + "/b/Blur.fs", "Fragment shader failed");
    bin.setSource(d + "/b/Blur.fs", R"(/*{"CATEGORIES":["Brand New"],"INPUTS":[]}*/ void main() {})");
    bin.clearPreviewError(d + "/b/Blur.fs"); // runs the filter before anyone called refresh()
    generators->setChecked(false);
    check(!shown(tree).contains("Blur.fs"), "a repaired shader is a generator now: a type tab off hides it");
    generators->setChecked(true);
    check(shown(tree) == QStringList({"Blur.fs"}), "and it still matches the name filter");
    search->setText("");
    {
        auto snapshot = bin.shaders(); // a copy of the list that outlives a change to it, as in the file operations
        bin.setSource(d + "/a/Plain.fs", R"(/*{"CATEGORIES":["Another"],"INPUTS":[]}*/ void main() {})");
        snapshot.clear();
        generators->setChecked(false);
        generators->setChecked(true);
    }
    bin.refresh();

    // Forgetting shaders
    bin.forget({d + "/b/NoHeader.fs"});
    check(shown(tree).size() == 5, "a forgotten shader leaves the list");
    // The saved session loads in the background
    {
        const QStringList paths = shaderFiles(d);
        const QString missing = d + "/gone/Missing.fs";
        QSettings saved(d + "/saved.ini", QSettings::IniFormat);
        QVariantMap entries;
        for (const auto &path : paths) entries.insert(QFileInfo(path).canonicalFilePath(), d);
        entries.insert(missing, d);
        saved.setValue("mediaBin/entries", entries);
        const auto spin = [&](MediaBin &b) {
            QElapsedTimer t;
            t.start();
            while (b.isLoading() && t.elapsed() < 10000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        };
        {
            MediaBin loaded;
            loaded.show();
            loaded.restoreSession(saved);
            check(loaded.isLoading() && loaded.shaders().isEmpty(), "restoring returns at once: the shaders come in afterwards");
            const QString wanted = QFileInfo(d + "/b/Blur.fs").canonicalFilePath();
            loaded.requestSelection(wanted); // before it has been read
            check(loaded.pendingSelectionPath() == wanted, "the selection asked for waits for its shader (and is saved if we quit)");
            QSettings midway(d + "/midway.ini", QSettings::IniFormat);
            loaded.saveSession(midway);
            check(midway.value("mediaBin/entries").toMap().size() == int(paths.size()) + 1,
                  "quitting mid-load keeps every saved shader, read or not");
            spin(loaded);
            check(!loaded.isLoading() && loaded.shaders().size() == paths.size(), "every shader that exists is loaded");
            auto *view = loaded.findChild<QTreeWidget *>();
            check(view->currentItem() && view->currentItem()->data(0, Qt::UserRole).toString() == wanted,
                  "the shader asked for before it arrived is selected when it has");
            QSettings after(d + "/after.ini", QSettings::IniFormat);
            loaded.saveSession(after);
            check(after.value("mediaBin/entries").toMap().size() == int(paths.size()), "a file that is gone is not kept");
        }
        {
            MediaBin cleared;
            cleared.restoreSession(saved);
            cleared.clear();
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < 200) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            check(!cleared.isLoading() && cleared.shaders().isEmpty(), "clearing mid-load drops what was still being read");
        }
        {
            // More shaders than one batch: a category only the last ones have stays unchecked, one that is gone is forgotten
            const QString big = d + "/big";
            QVariantMap many;
            for (int i = 0; i < 1600; ++i) {
                const QString file = big + QString("/S%1.fs").arg(i, 4, 10, QChar('0'));
                write(file, i < 1590 ? R"(/*{"CATEGORIES":["Early"],"INPUTS":[]}*/ void main() {})"
                                     : R"(/*{"CATEGORIES":["Late"],"INPUTS":[]}*/ void main() {})");
                many.insert(QFileInfo(file).canonicalFilePath(), big);
            }
            QSettings session(d + "/big.ini", QSettings::IniFormat);
            session.setValue("mediaBin/entries", many);
            session.setValue(SettingsKeys::BinDisabledCategories, QStringList({"late", "nowhere"}));
            MediaBin large;
            large.restoreSession(session);
            spin(large);
            QSettings kept(d + "/bigKept.ini", QSettings::IniFormat);
            large.saveSession(kept);
            check(large.shaders().size() == 1600 &&
                      kept.value(SettingsKeys::BinDisabledCategories).toStringList() == QStringList({"late"}),
                  "a category that comes with a later batch stays unchecked");
        }
        {
            MediaBin early; // destroyed while the worker reads: no crash, no wait for the whole list
            early.restoreSession(saved);
        }
    }
    // Reload from disk
    {
        MediaBin reloadBin;
        reloadBin.show();
        const QString base = d + "/reload";
        write(base + "/Edited.fs", R"(/*{"CATEGORIES":["Before"],"INPUTS":[]}*/ void main() {})");
        write(base + "/Same.fs", R"(/*{"CATEGORIES":["Stay"],"INPUTS":[]}*/ void main() {})");
        write(base + "/Gone.fs", R"(/*{"INPUTS":[]}*/ void main() {})");
        reloadBin.addFiles(shaderFiles(base), base);
        const QString realBase = QFileInfo(base).canonicalFilePath(); // (a file that is gone has no canonical path)
        const auto at = [&](const char *name) { return realBase + "/" + name; };
        MediaBin::ReloadReport report;
        int answers = 0;
        QObject::connect(&reloadBin, &MediaBin::reloaded, &reloadBin, [&](const MediaBin::ReloadReport &r) { report = r; ++answers; });
        reloadBin.setPreviewError(at("Edited.fs"), "Fragment shader failed");
        reloadBin.setPreviewError(at("Same.fs"), "Fragment shader failed");
        write(base + "/Edited.fs.new", R"(/*{"CATEGORIES":["After"],"INPUTS":[{"NAME":"inputImage","TYPE":"image"}]}*/ void main() {})");
        QFile::remove(base + "/Edited.fs");
        QFile::rename(base + "/Edited.fs.new", base + "/Edited.fs"); // now an FX, in another category
        QFile::remove(base + "/Gone.fs");
        reloadBin.reload({at("Edited.fs"), at("Same.fs"), at("Gone.fs")});
        check(answers == 1 && report.reloaded == 2 && report.changed == 1 && report.missing == 1 &&
                  report.changedPaths == QStringList({at("Edited.fs")}), "reload reports what was read, changed and missing");
        check(reloadBin.shader(at("Edited.fs")).type() == ISFType::FX, "a shader edited on disk comes in (its type too)");
        check(reloadBin.shader(at("Gone.fs")).path == at("Gone.fs"), "a file that is gone is kept as it was");
        auto *view = reloadBin.findChild<QTreeWidget *>();
        const auto boxes = reloadBin.findChildren<QCheckBox *>();
        check(std::any_of(boxes.begin(), boxes.end(), [](QCheckBox *c) { return c->text() == "After"; }) &&
                  !std::any_of(boxes.begin(), boxes.end(), [](QCheckBox *c) { return c->text() == "Before"; }),
              "its categories are rebuilt");
        QPushButton *errors = nullptr;
        for (auto *b : reloadBin.findChildren<QPushButton *>()) if (b->objectName() == "errorType") errors = b;
        check(errors, "the ERR tab");
        // ERR: Same.fs failed and its file did not change, so it still does; Edited.fs is unknown again, so it does not
        const QStringList filtered = reloadBin.filteredErrors();
        check(filtered == QStringList({at("Same.fs")}), "an unchanged shader keeps its ERR status; an edited one leaves it");
        check(shown(view).contains("Edited.fs"), "the edited shader is in the list");

        // Many: read in the background
        const QString many = d + "/many";
        for (int i = 0; i < 320; ++i) write(QString("%1/m%2.fs").arg(many).arg(i, 3, 10, QChar('0')), R"(/*{"INPUTS":[]}*/ void main() {})");
        MediaBin bigBin;
        bigBin.show();
        bigBin.addFiles(shaderFiles(many), many);
        for (const int i : {7, 100, 250})
            write(QString("%1/m%2.fs").arg(many).arg(i, 3, 10, QChar('0')), R"(/*{"CATEGORIES":["Late"],"INPUTS":[]}*/ void main() {})");
        MediaBin::ReloadReport big;
        int bigSignals = 0;
        QObject::connect(&bigBin, &MediaBin::reloaded, &bigBin, [&](const MediaBin::ReloadReport &r) { big = r; ++bigSignals; });
        bigBin.reload(bigBin.shaders().keys());
        check(bigBin.isLoading() && bigSignals == 0, "reloading many shaders is done in the background");
        QElapsedTimer waited;
        waited.start();
        while (bigBin.isLoading() && waited.elapsed() < 10000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        check(bigSignals == 1 && big.reloaded == 320 && big.changed == 3 && big.missing == 0, "the background reload reports like the other");
        const auto bigBoxes = bigBin.findChildren<QCheckBox *>();
        check(std::any_of(bigBoxes.begin(), bigBoxes.end(), [](QCheckBox *c) { return c->text() == "Late"; }),
              "what changed shows in its categories");
        bigBin.reload({}); // nothing to read
        check(bigSignals == 2 && big.reloaded == 0, "reloading nothing still answers");
    }

    {
        // Tags: collections the user makes, kept by the app
        MediaBin tagBin;
        tagBin.resize(400, 700);
        tagBin.show();
        tagBin.addFiles(shaderFiles(d + "/a") + shaderFiles(d + "/b"), d);
        auto *tagTree = tagBin.findChild<QTreeWidget *>();
        const auto wave = d + "/a/WaveGen.fs", plain = d + "/a/Plain.fs", blur = d + "/b/Blur.fs", plainB = d + "/b/Plain.fs";
        int changes = 0;
        QObject::connect(&tagBin, &MediaBin::tagsChanged, &tagBin, [&] { ++changes; });
        const auto everything = shown(tagTree);
        check(tagBin.tags().isEmpty() && tagBin.shownTag().isEmpty(), "a new bin has no tags");

        tagBin.setTag({wave, blur}, "Favorites", true);
        check(tagBin.tags() == QStringList{"Favorites"} && tagBin.tagCount("Favorites") == 2 && changes == 1, "a tag is made by tagging");
        tagBin.setTag({plain}, " favorites ", true);
        check(tagBin.tags() == QStringList{"Favorites"} && tagBin.tagCount("Favorites") == 3,
              "names are unique whatever their case and spaces: the existing tag is used");
        check(tagBin.tagsOf(wave) == QStringList{"Favorites"} && tagBin.tagsOf(plainB).isEmpty(), "what a shader has");
        check(tagBin.shaders().contains(wave) && tagBin.findChild<QTreeWidget *>()->topLevelItemCount() > 0, "tagging leaves the shaders alone");

        tagBin.showTag("Favorites");
        check(tagBin.shownTag() == "Favorites" && shown(tagTree) == QStringList({"Blur.fs", "Plain.fs", "WaveGen.fs"}),
              "showing a tag lists only its shaders");
        search->clear();
        tagBin.setTag({plain}, "Favorites", false);
        check(shown(tagTree) == QStringList({"Blur.fs", "WaveGen.fs"}), "untagging takes a shader out of what is shown");
        tagBin.setTag({plain}, "Favorites", true);
        tagBin.showTag({});
        check(shown(tagTree) == everything, "showing no tag lists everything again");

        tagBin.setTag({blur, plainB}, "Blurry", true);
        tagBin.renameTag("Blurry", "favorites"); // onto an existing tag: the two become one
        check(tagBin.tags() == QStringList{"Favorites"} && tagBin.tagCount("Favorites") == 4, "renaming onto a tag merges them");
        tagBin.renameTag("Favorites", "Best");
        check(tagBin.tags() == QStringList{"Best"} && tagBin.tagCount("Best") == 4, "a tag can be renamed");
        const auto tip = tagBin.findChild<QTreeWidget *>()->topLevelItem(0);
        check(tip != nullptr, "the list has rows");
        bool tooltipSeen = false;
        for (QTreeWidgetItemIterator it(tagTree); *it; ++it)
            tooltipSeen |= (*it)->toolTip(0).contains("Tags: Best");
        check(tooltipSeen, "a tagged shader says so in its tooltip");

        // saved with the session and read back
        QTemporaryDir settingsDir;
        QSettings saved(settingsDir.filePath("tags.ini"), QSettings::IniFormat);
        tagBin.showTag("Best");
        tagBin.saveSession(saved);
        saved.sync();
        {
            MediaBin again;
            again.show();
            QSettings read(settingsDir.filePath("tags.ini"), QSettings::IniFormat);
            again.restoreSession(read);
            check(again.tags() == QStringList{"Best"} && again.tagsOf(wave) == QStringList{"Best"} && again.shownTag() == "Best",
                  "tags and the shown tag come back with the session");
        }

        tagBin.forget({plainB});
        check(tagBin.tagCount("Best") == 3 && tagBin.tagsOf(plainB).isEmpty(), "a forgotten shader leaves its tags");
        tagBin.deleteTag("Best");
        check(tagBin.tags().isEmpty() && tagBin.shownTag().isEmpty() && shown(tagTree).size() == everything.size() - 1,
              "deleting the shown tag shows everything and keeps the shaders");
        tagBin.setTag({wave}, "Solo", true);
        tagBin.showTag("Solo");
        tagBin.setTag({wave}, "Solo", false);
        check(tagBin.tags().isEmpty() && tagBin.shownTag().isEmpty(), "a tag with no shader is gone, and so is its filter");
        tagBin.showTag("Nothing");
        check(tagBin.shownTag().isEmpty(), "showing a tag that does not exist shows everything");
    }
    // A type tab that is on has its type's colour on its contour; "All" and a tab that is off keep the shared one
    {
        AppStyle::apply(app); // last: it changes the look of the whole application
        MediaBin styled;
        styled.resize(400, 700);
        styled.show();
        QApplication::processEvents();
        const auto edges = [&](const char *name, const QColor &colour) {
            auto *tab = styled.findChild<QPushButton *>(name);
            const QImage image = tab->grab().toImage();
            return image.pixelColor(0, image.height() / 2) == colour && image.pixelColor(image.width() / 2, image.height() - 1) == colour;
        };
        for (const auto &info : shaderTypes()) {
            auto *tab = styled.findChild<QPushButton *>(info.objectName);
            check(edges(qPrintable(info.objectName), info.color), "a type tab that is on is outlined in its colour");
            tab->setChecked(false);
            check(!edges(qPrintable(info.objectName), info.color), "a type tab that is off has the shared contour");
            // Just clicked off, so focused: a shade of its colour, never the accent
            styled.activateWindow();
            tab->setFocus();
            QApplication::processEvents();
            const QImage focused = tab->grab().toImage();
            const QColor side = focused.pixelColor(0, focused.height() / 2);
            check(tab->hasFocus() && side != QColor(pxs::graphite().link) && side != info.color
                      && qAbs(side.hue() - info.color.hue()) < 45, "a type tab that is off and focused has a shade of its colour");
            tab->setChecked(true);
            check(!edges("allTypes", info.color), "All keeps its own contour");
        }
    }
    if (failures == 0) std::printf("ALL OK\n");
    return failures ? 1 : 0;
}
