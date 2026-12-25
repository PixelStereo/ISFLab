// The point pad of the Parameters panel, its X and Y sliders and the preview hold one value.
#include "ISFScanner.h"
#include "ParameterPanel.h"
#include "ShaderPreview.h"
#include "SliderField.h"
#include <QApplication>
#include <QJsonDocument>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QVector2D>
#include <cmath>

namespace {
void click(QWidget *widget, const QPointF &at) {
    for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent event(type, at, widget->mapToGlobal(at), Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(widget, &event);
    }
}
}

int main(int argc, char **argv) {
    QStandardPaths::setTestModeEnabled(true);
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("ISFLabTest");
    QCoreApplication::setApplicationName("PanelTest");
    ShaderPreview preview;
    QPushButton animation;
    ParameterPanel panel(&preview, &animation);
    const struct { const char *what, *input; QVector2D start; } cases[] = {
        {"a declared range", R"("MIN":[0,0],"MAX":[1,1],"DEFAULT":[0.25,0.75])", {0.25f, 0.75f}},
        {"no range, a default beyond -1 to 1", R"("DEFAULT":[3,-5])", {3, -5}},
    };
    for (const auto &[what, input, start] : cases) {
        const QByteArray source = QByteArray(R"(/*{"INPUTS":[{"NAME":"centre","TYPE":"point2D",)") + input +
                                  "}]}*/ void main() { gl_FragColor = vec4(centre, 0.0, 1.0); }";
        const auto header = *ISFScanner::header(source);
        preview.load(source, header, {});
        panel.rebuild(header, {});
        panel.resize(320, 300);
        panel.show();
        QApplication::processEvents();
        QWidget *pad = nullptr;
        for (auto *child : panel.findChildren<QWidget *>())
            if (child->accessibleName() == "XY position") pad = child;
        const auto fields = panel.findChildren<pxs::SliderField *>();
        if (!pad || fields.size() != 2) qFatal("%s: the pad or its sliders are missing", what);
        const auto check = [&](const char *when, bool atStart) {
            const auto value = preview.value("centre").value<QVector2D>();
            if (std::abs(fields[0]->value() - value.x()) > 1e-3 || std::abs(fields[1]->value() - value.y()) > 1e-3)
                qFatal("%s, %s: the sliders do not show the point", what, when);
            if (((value - start).length() < 1e-3f) != atStart)
                qFatal("%s, %s: wrong point %f %f", what, when, double(value.x()), double(value.y()));
        };
        check("at first", true);
        click(pad, QPointF(pad->width() / 2., pad->height() / 2.));
        check("after a click", false);
        click(pad, QPointF(pad->width() / 2., pad->height() / 2.)); // the second of a double click
        check("after a double click", true);
    }
    return 0;
}
