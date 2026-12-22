"""Writes the inputs of the qt2dil host suite (dil/convert/dev/cases/<case>/in, check.txt, expect.list).

The cases are small Qt projects, one rule or stage each. Re-run after adding a case; it never touches expect/
(that is `qt2dil-test.ps1 -Accept`, after the output has been read).

    python dil/convert/dev/make-cases.py
"""
import os, textwrap

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cases')

CMAKE = '''cmake_minimum_required(VERSION 3.16)
project(demo VERSION 1.2.3 LANGUAGES CXX)
find_package(Qt6 REQUIRED COMPONENTS Quick QuickControls2%(extra_comp)s)
qt_add_executable(demo main.cpp%(sources)s)
qt_add_qml_module(demo
    URI demo
    VERSION 1.0
    QML_FILES %(qml)s
%(extra)s)
'''

MAIN = '''#include <QGuiApplication>
#include <QQmlApplicationEngine>

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    app.setApplicationName("demo");
    app.setApplicationDisplayName("Demo App");
    QQmlApplicationEngine engine;
    engine.loadFromModule("demo", "Main");
    return app.exec();
}
'''

CASES = {}


def case(name, files, expect, checks=(), qml=None, sources=(), extra='', extra_comp='', main=None, args=''):
    qml_files = qml if qml is not None else [f for f in files if f.endswith('.qml')]
    cm = CMAKE % dict(qml=' '.join(qml_files), extra=extra, sources=''.join(' ' + s for s in sources), extra_comp=extra_comp)
    f = {'CMakeLists.txt': cm, 'main.cpp': main or MAIN}
    f.update(files)
    CASES[name] = dict(files=f, expect=list(expect), checks=list(checks), args=args)


case('smoke',
     {'qml/Main.qml': '''import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    width: 360
    height: 640
    title: "Demo"

    Rectangle {
        anchors.fill: parent
        color: "#336699"
        Text {
            anchors.centerIn: parent
            text: qsTr("Hello")
            color: "white"
        }
    }
}
'''},
     ['ui/main.dil', 'CMakeLists.txt', 'main.cpp'],
     ['metric todos = 0', 'metric elements = 3', 'metric elements_ok = 3', 'compiles ui/main.dil',
      'contains CMakeLists.txt project(demo VERSION 1.2.3 LANGUAGES CXX C)', 'contains main.cpp app.run<ui::Main>()',
      'contains AndroidManifest.xml android:label="Demo App"'])

case('rule-imports-file-as-type',
     {'qml/Main.qml': '''import QtQuick
import QtQuick.Controls
import demo

ApplicationWindow {
    visible: true
    Badge { label: "hi" }
}
''',
      'qml/Badge.qml': '''import QtQuick

// A badge.
Rectangle {
    property string label: ""
    radius: 8
    width: 60
    height: 24
    Text { text: label }
}
'''},
     ['ui/main.dil', 'ui/badge.dil'],
     ['metric todos = 0', 'compiles ui/main.dil', 'absent ui/main.dil import QtQuick', 'contains ui/main.dil import "badge.dil"',
      'contains ui/badge.dil Badge : Rectangle', 'contains ui/badge.dil // A badge.'])

case('rule-singleton',
     {'qml/Main.qml': '''import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Text { text: "size " + Style.size; font.pixelSize: Style.size }
}
''',
      'qml/Style.qml': '''pragma Singleton
import QtQuick

QtObject {
    readonly property int size: 14
    property color accent: "#ff8800"
}
'''},
     ['ui/main.dil', 'ui/style.dil'],
     ['metric todos = 0', 'compiles ui/main.dil', 'contains ui/style.dil global Style', 'contains ui/main.dil import "style.dil"'],
     extra='set_source_files_properties(qml/Style.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)\n')

case('rule-brace-escape',
     {'qml/Main.qml': '''import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Text { text: "json: {\\"a\\": 1}" }
    Text { text: 'braces {} here' }
}
'''},
     ['ui/main.dil'],
     ['metric todos = 0', 'compiles ui/main.dil', 'contains ui/main.dil \\{'])

case('rule-assets',
     {'qml/Main.qml': '''import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Image { source: "qrc:/images/logo.png"; width: 32; height: 32 }
    Image { source: "../images/logo.png"; width: 32; height: 32 }
}
''',
      'images/logo.png': None,   # a real 1x1 png, written below
      'res.qrc': '''<RCC>
    <qresource prefix="/images">
        <file alias="logo.png">images/logo.png</file>
    </qresource>
</RCC>
'''},
     ['ui/main.dil'],
     ['metric todos = 0', 'compiles ui/main.dil', 'contains ui/main.dil source: "images/logo.png"'],
     sources=['res.qrc'])

case('rule-builtin-collision',
     {'qml/Main.qml': '''import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Row { n: 2 }
}
''',
      'qml/Row.qml': '''import QtQuick

Item {
    property int n: 1
}
'''},
     ['ui/main.dil', 'ui/app_row.dil'],
     ['metric todos = 0', 'compiles ui/main.dil', 'contains ui/app_row.dil AppRow : Item'])

case('gate-stubs',
     {'qml/Main.qml': '''import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Rectangle {
        id: box
        width: 100
        height: 50
        color: "red"
        bogusProperty: 5
        Text { text: "ok" }
    }
    VideoSurface { width: 10 }
}
'''},
     ['ui/main.dil'],
     ['metric todos >= 2', 'compiles ui/main.dil', 'contains ui/main.dil TODO(qt2dil:', 'contains ui/main.dil | bogusProperty: 5'])

case('bridge-context-property',
     {'qml/Main.qml': '''import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Text { text: Backend.greeting + " " + Backend.add(2, 3) }
    Button { text: "Go"; onClicked: Backend.reset() }
    Connections { target: Backend; function onGreetingChanged() { console.log("changed") } }
}
''',
      'src/backend.h': '''#pragma once
#include <QObject>
#include <QString>

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString greeting READ greeting NOTIFY greetingChanged)
    Q_PROPERTY(int count READ count WRITE setCount NOTIFY countChanged)
public:
    static Backend& instance();
    QString greeting() const { return m_greeting; }
    int count() const { return m_count; }
    void setCount(int c) { if (c != m_count) { m_count = c; emit countChanged(); } }
    Q_INVOKABLE int add(int a, int b) const { return a + b; }
    Q_INVOKABLE void reset();
signals:
    void greetingChanged();
    void countChanged();
private:
    Backend() = default;
    QString m_greeting = QStringLiteral("hello");
    int m_count = 0;
};
''',
      'src/backend.cpp': '''#include "backend.h"

Backend& Backend::instance() { static Backend b; return b; }

void Backend::reset()
{
    m_greeting = QStringLiteral("reset");
    m_count = 0;
    emit greetingChanged();
    emit countChanged();
}
'''},
     ['ui/globals.dil', 'src/qt2dil_bridge.cpp', 'src/backend.h', 'src/backend.cpp', 'ui/main.dil'],
     ['metric todos = 0', 'compiles ui/main.dil', 'compiles ui/globals.dil', 'contains ui/globals.dil global Backend',
      'contains ui/globals.dil readonly property string greeting', 'contains ui/main.dil import "globals.dil"'],
     sources=['src/backend.cpp', 'src/backend.h'],
     main=MAIN.replace('#include <QQmlApplicationEngine>', '#include <QQmlApplicationEngine>\n#include <QQmlContext>\n#include "src/backend.h"')
               .replace('    engine.loadFromModule', '    engine.rootContext()->setContextProperty("Backend", &Backend::instance());\n    engine.loadFromModule'))

case('cxx-rewrite',
     {'qml/Main.qml': '''import QtQuick
import QtQuick.Controls

ApplicationWindow { visible: true }
''',
      'src/util.h': '''#pragma once
#include <QList>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

class Util : public QObject {
    Q_OBJECT
    Q_PROPERTY(int total READ total NOTIFY totalChanged)
public:
    explicit Util(QObject* parent = nullptr);
    int total() const { return m_total; }
    Q_INVOKABLE QString describe(const QString& name, int n) const;
    QStringList words(const QString& text) const;
public slots:
    void tick();
signals:
    void totalChanged();
    void said(const QString& what, int count);
private:
    int m_total = 0;
    QMap<QString, int> m_seen;
    QList<int> m_values;
    QTimer m_timer;
};
''',
      'src/util.cpp': '''#include "util.h"
#include <QDebug>

Util::Util(QObject* parent) : QObject(parent)
{
    connect(&m_timer, &QTimer::timeout, this, &Util::tick);
    m_timer.setInterval(500);
    m_timer.start();
}

QString Util::describe(const QString& name, int n) const
{
    return QStringLiteral("%1 has %2").arg(name).arg(n);
}

QStringList Util::words(const QString& text) const
{
    QStringList out = text.trimmed().split(' ', Qt::SkipEmptyParts);
    for (QString& w : out)
        w = w.toLower();
    return out;
}

void Util::tick()
{
    m_total += qBound(0, m_values.size(), 10);
    m_seen.insert("tick", m_total);
    if (m_seen.contains("tick") && !m_values.isEmpty())
        qDebug() << "total" << m_total;
    emit totalChanged();
    emit said("tick", m_total);
}
'''},
     ['src/util.h', 'src/util.cpp'],
     ['contains src/util.h qt2dil::Signal<std::string, int> said;', 'contains src/util.h qt2dil::Map<std::string, int> m_seen', 'absent src/util.h Q_OBJECT',
      'contains src/util.cpp qt2dil::connect((m_timer).timeout, this, &Util::tick)',
      'contains src/util.cpp qt2dil::arg(qt2dil::arg(std::string("%1 has %2"), name), n)',
      'contains src/util.cpp qt2dil::split(qt2dil::trimmed(text), \' \', false)',
      'contains src/util.cpp qt2dil::contains(m_seen, "tick")', 'contains src/util.cpp qt2dil::is_empty(m_values)',
      'contains src/util.cpp qt2dil::to_lower(w)', 'absent src/util.cpp emit ', 'metric cpp_flags = 0'],
     sources=['src/util.cpp', 'src/util.h'])


# ---- Q8: translations ------------------------------------------------------------
case('i18n-ts',
     {'qml/Main.qml': """import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Text { text: qsTr("Hello") }
    Text { text: qsTr("%n file(s)", "", 2) }
}
""",
      'i18n/app_pt_BR.ts': """<?xml version="1.0" encoding="utf-8"?>
<!DOCTYPE TS>
<TS version="2.1" language="pt_BR" sourcelanguage="en">
<context>
    <name>Main</name>
    <message>
        <location filename="../qml/Main.qml" line="6"/>
        <source>Hello</source>
        <translation>Ol&#225; &amp; bem-vindo</translation>
    </message>
    <message numerus="yes">
        <location filename="../qml/Main.qml" line="7"/>
        <source>%n file(s)</source>
        <translation>
            <numerusform>%n arquivo</numerusform>
            <numerusform>%n arquivos</numerusform>
        </translation>
    </message>
    <message>
        <source>Unfinished text</source>
        <translation type="unfinished"></translation>
    </message>
    <message>
        <source>Gone</source>
        <translation type="vanished">Sumiu</translation>
    </message>
</context>
</TS>
"""},
     ['i18n/pt_BR.po'],
     ['metric todos <= 2', 'contains i18n/pt_BR.po msgstr "Ol\u00e1 & bem-vindo"', 'contains i18n/pt_BR.po msgstr[1] "%n arquivos"',
      'contains i18n/pt_BR.po msgid_plural "%n file(s)"', 'contains i18n/pt_BR.po #, fuzzy', 'absent i18n/pt_BR.po Sumiu',
      'contains i18n/pt_BR.po Language: pt_BR', 'contains i18n/pt_BR.po plural=(n > 1)', 'compiles ui/main.dil'],
     extra='qt_add_translations(demo TS_FILES i18n/app_pt_BR.ts)\n')

# ---- Q8: pictures named while running ----------------------------------------------
case('icons-dynamic',
     {'qml/Main.qml': """import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    property string which: "star"
    Image { source: "qrc:/icons/" + which + ".svg"; width: 24; height: 24 }
    Repeater {
        model: 3
        delegate: Image { source: "qrc:/icons/star.svg" }
    }
    Text { text: "\\uf015"; font.family: "Font Awesome 6 Free" }
}
""",
      'icons/star.svg': """<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24"><path d="M12 2l3 7h7l-5.5 4.5L18 21l-6-4-6 4 1.5-7.5L2 9h7z"/></svg>
""",
      'icons/home.svg': """<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24"><path d="M3 12l9-9 9 9v9H3z"/></svg>
""",
      'res.qrc': """<RCC>
    <qresource prefix="/icons">
        <file alias="star.svg">icons/star.svg</file>
        <file alias="home.svg">icons/home.svg</file>
    </qresource>
</RCC>
"""},
     ['ui/main.dil'],
     ['contains CMakeLists.txt ICONS', 'contains ui/main.dil source: "icons/" + which + ".svg"', 'contains CONVERSION.md listed under ICONS',
      'contains CONVERSION.md without sourceSize', 'contains CONVERSION.md private-use glyphs'],
     sources=['res.qrc'])

# ---- Q7: a list model --------------------------------------------------------------
case('model-rows',
     {'qml/Main.qml': """import QtQuick
import QtQuick.Controls

ApplicationWindow { visible: true }
""",
      'src/item.h': """#pragma once
#include <QString>

struct Item {
    QString title;
    int count = 0;
    bool done = false;
    double ratio = 0.5;
};
""",
      'src/itemmodel.h': """#pragma once
#include <QAbstractListModel>
#include <QList>
#include "item.h"

class ItemModel : public QAbstractListModel {
    Q_OBJECT
public:
    enum Roles { TitleRole = Qt::UserRole + 1, CountRole, DoneRole, RatioRole, LabelRole };
    explicit ItemModel(QObject* parent = nullptr);
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
private:
    QList<Item> m_items;
};
""",
      'src/itemmodel.cpp': """#include "itemmodel.h"

ItemModel::ItemModel(QObject* parent) : QAbstractListModel(parent) {}

int ItemModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : m_items.size();
}

QHash<int, QByteArray> ItemModel::roleNames() const
{
    return {
        {TitleRole, "title"},
        {CountRole, "count"},
        {DoneRole, "done"},
        {RatioRole, "ratio"},
        {LabelRole, "label"},
    };
}

QVariant ItemModel::data(const QModelIndex& index, int role) const
{
    const Item& item = m_items.at(index.row());
    switch (role) {
    case TitleRole: return item.title;
    case CountRole: return item.count;
    case DoneRole: return item.done;
    case RatioRole: return item.ratio;
    case LabelRole: return QStringLiteral("%1 (%2)").arg(item.title).arg(item.count);
    }
    return {};
}
"""},
     ['ui/globals.dil', 'src/qt2dil_models.h'],
     ['contains ui/globals.dil struct ItemRow', 'contains ui/globals.dil title: string', 'contains ui/globals.dil count: int',
      'contains ui/globals.dil done: bool', 'contains ui/globals.dil ratio: real', 'contains ui/globals.dil label: string',
      'contains src/qt2dil_models.h using ItemRows = dil::VecModel<ui::ItemRow>', 'compiles ui/globals.dil'],
     sources=['src/itemmodel.cpp', 'src/itemmodel.h', 'src/item.h'])

# ---- Q7: a painted item ---------------------------------------------------------------
case('native-element',
     {'qml/Main.qml': """import QtQuick
import QtQuick.Controls
import Demo

ApplicationWindow {
    visible: true
    Gauge { width: 100; height: 100; value: 0.5 }
}
""",
      'src/gauge.h': """#pragma once
#include <QPainter>
#include <QQuickPaintedItem>

class Gauge : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(double value READ value WRITE setValue NOTIFY valueChanged)
    Q_PROPERTY(bool showTicks READ showTicks WRITE setShowTicks)
public:
    explicit Gauge(QQuickItem* parent = nullptr);
    void paint(QPainter* painter) override;
    double value() const { return m_value; }
    void setValue(double v) { m_value = v; emit valueChanged(); update(); }
    bool showTicks() const { return m_ticks; }
    void setShowTicks(bool t) { m_ticks = t; update(); }
    Q_INVOKABLE void reset();
signals:
    void valueChanged();
private:
    double m_value = 0;
    bool m_ticks = false;
};
""",
      'src/gauge.cpp': """#include "gauge.h"

Gauge::Gauge(QQuickItem* parent) : QQuickPaintedItem(parent) {}

void Gauge::paint(QPainter* painter)
{
    painter->drawLine(0, 0, width(), height());
}

void Gauge::reset() { setValue(0); }
""",
      'src/regs.cpp': """#include <QQmlEngine>
#include "gauge.h"

void registerTypes()
{
    qmlRegisterType<Gauge>("Demo", 1, 0, "Gauge");
}
"""},
     ['ui/gauge.dil'],
     ['contains ui/gauge.dil native element Gauge : PaintedItem class "Gauge"', 'contains ui/gauge.dil property real value',
      'contains ui/gauge.dil property bool showTicks', 'contains ui/gauge.dil function reset()', 'contains ui/gauge.dil signal valueChanged()',
      'contains src/gauge.cpp dil::Painter& painter', 'contains src/gauge.cpp painter.drawLine', 'compiles ui/gauge.dil'],
     sources=['src/gauge.cpp', 'src/gauge.h', 'src/regs.cpp'])


# ---- the typing rules -----------------------------------------------------------
case('rule-var-typing',
     {'qml/Main.qml': """import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    property var count: 0
    property var ratio: 1.5
    property var heading: "hello"
    property var on: true
    property url source: ""
    property double zoom: 1
    property var items: [ { name: "a", n: 1 }, { name: "b", n: 2 } ]
    Text { text: heading + count + items.length }
}
"""},
     ['ui/main.dil'],
     ['metric todos = 0', 'compiles ui/main.dil', 'contains ui/main.dil property int count: 0', 'contains ui/main.dil property real ratio: 1.5',
      'contains ui/main.dil property string heading: "hello"', 'contains ui/main.dil property bool on: true', 'contains ui/main.dil property string source',
      'contains ui/main.dil property real zoom', 'contains ui/main.dil property list<MainItem> items', 'contains ui/main.dil struct MainItem'])

case('rule-param-typing',
     {'qml/Main.qml': """import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Card { id: card }
    Component.onCompleted: card.show("hi", 3)
}
""",
      'qml/Card.qml': """import QtQuick

Item {
    function show(text, n) { label.text = text + n }
    Text { id: label }
}
"""},
     ['ui/card.dil'],
     ['metric todos = 0', 'compiles ui/main.dil', 'contains ui/card.dil function show(text: string, n: int)'])

case('rule-font-weight',
     {'qml/Main.qml': """import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Text { text: "a"; font.weight: Font.DemiBold }
    Text { text: "b"; font.weight: Font.Normal }
}
"""},
     ['ui/main.dil'],
     ['metric todos = 0', 'compiles ui/main.dil', 'contains ui/main.dil font.weight: 600', 'contains ui/main.dil font.weight: 400'])

case('rule-overlay',
     {'qml/Main.qml': """import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Popup {
        id: pop
        parent: Overlay.overlay
        width: Overlay.overlay ? Overlay.overlay.width - 20 : 100
        height: 40
    }
}
"""},
     ['ui/main.dil'],
     ['metric todos = 0', 'compiles ui/main.dil', 'absent ui/main.dil parent: Overlay.overlay', 'contains ui/main.dil width: true ? Screen.width - 20 : 100'])

case('rule-singleton-window',
     {'qml/Main.qml': """import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Text { text: Shell.portrait ? "tall" : "wide" }
}
""",
      'qml/Shell.qml': """pragma Singleton
import QtQuick

QtObject {
    property Window window
    readonly property bool portrait: window ? window.width < window.height : false
}
"""},
     ['ui/shell.dil'],
     ['metric todos = 0', 'compiles ui/main.dil', 'absent ui/shell.dil property Window', 'contains ui/shell.dil true ? Screen.width < Screen.height : false'],
     extra='set_source_files_properties(qml/Shell.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)\n')

case('rule-binding-conversion',
     {'qml/Main.qml': """import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    property int size: "17"
    property bool flag: "true"
    Text { text: size }
}
"""},
     ['ui/main.dil'],
     ['compiles ui/main.dil', 'contains ui/main.dil property int size: parseInt("17")', 'contains ui/main.dil property bool flag: ("true") === "true"'])

case('rule-stackview',
     {'qml/Main.qml': """import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    StackView {
        id: stack
        anchors.fill: parent
        initialItem: Page {
            id: home
            Button { text: "go"; onClicked: stack.push("Detail.qml", {}) }
        }
    }
}
""",
      'qml/Detail.qml': """import QtQuick
import QtQuick.Controls

Page {
    Button { text: "back"; onClicked: stack.pop() }
}
"""},
     ['ui/main.dil', 'ui/detail.dil'],
     ['metric todos = 0', 'compiles ui/main.dil', 'contains ui/main.dil initialItem: home', 'contains ui/main.dil stack.push(stack_Detail)',
      'contains ui/main.dil onPopRequested: stack.pop()', 'contains ui/detail.dil signal popRequested()', 'contains ui/detail.dil popRequested()'])

case('rule-global-assigned',
     {'qml/Main.qml': """import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    Component.onCompleted: Style.size = 20
    Text { text: "x"; font.pixelSize: Style.size }
}
""",
      'qml/Style.qml': """pragma Singleton
import QtQuick

QtObject {
    property int size: Math.round(2.5 * 4)
}
"""},
     ['ui/style.dil'],
     ['compiles ui/main.dil', 'contains ui/style.dil property int size: 0   // TODO(qt2dil:', 'todo global-assigned 1'],
     extra='set_source_files_properties(qml/Style.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)\n')

case('rule-binding-element',
     {'qml/Main.qml': """import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    property bool wide: true
    Rectangle { id: box; width: 10; height: 10; color: "white" }
    Binding { target: box; property: "color"; value: wide ? "red" : "blue"; when: true }
}
"""},
     ['ui/main.dil'],
     ['metric todos = 0', 'compiles ui/main.dil', 'contains ui/main.dil on: box.color'])

case('rule-struct-literal',
     {'qml/Main.qml': """import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    ComboBox {
        textRole: "text"
        model: [ { text: "A", value: 1 }, { text: "B", value: 2 } ]
    }
}
"""},
     ['ui/main.dil'],
     ['metric todos = 0', 'compiles ui/main.dil', 'contains ui/main.dil struct MainEntry', 'contains ui/main.dil MainEntry { text: "A", value: 1 }'])

case('rule-create-component',
     {'qml/Main.qml': """import QtQuick
import QtQuick.Controls

ApplicationWindow {
    visible: true
    id: win
    Item { id: holder }
    Component.onCompleted: Qt.createComponent("Badge.qml").createObject(holder, {})
}
""",
      'qml/Badge.qml': """import QtQuick

Rectangle { width: 10; height: 10 }
"""},
     ['ui/main.dil'],
     ['compiles ui/main.dil', 'contains ui/main.dil Badge.create(holder, {})'])

import struct, zlib


def make_png(w=2, h=2):
    def chunk(tag, data):
        c = struct.pack('>I', len(data)) + tag + data
        return c + struct.pack('>I', zlib.crc32(tag + data) & 0xffffffff)
    raw = b''.join(bytes([0]) + bytes([0x33, 0x66, 0x99, 0xff]) * w for _ in range(h))
    sig = bytes([0x89]) + b'PNG' + bytes([0x0d, 0x0a, 0x1a, 0x0a])
    return sig + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b'')


PNG = make_png()

for name, c in CASES.items():
    d = os.path.join(ROOT, name)
    for rel, content in c['files'].items():
        p = os.path.join(d, 'in', rel.replace('/', os.sep))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        if content is None:
            open(p, 'wb').write(PNG)
        else:
            open(p, 'w', encoding='utf-8', newline='').write(content)
    open(os.path.join(d, 'expect.list'), 'w', encoding='utf-8', newline='').write('\n'.join(c['expect']) + '\n')
    open(os.path.join(d, 'check.txt'), 'w', encoding='utf-8', newline='').write('\n'.join(c['checks']) + '\n')
    if c['args']:
        open(os.path.join(d, 'args.txt'), 'w', encoding='utf-8', newline='').write(c['args'] + '\n')
print(len(CASES), 'cases written under', ROOT)
