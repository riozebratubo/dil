
    // ---- review 2026-11-21c ------------------------------------------------------
    // A piece that stretches counts at its least when choosing what goes into
    // ⋯; a group whose items give no action is one ⋯ row, named by its items.
    property real bar5W: 200
    EditableToolBar {
        id: bar5
        x: 0
        y: 160
        width: root.bar5W
        padding: 0
        spacing: 0
        barHeight: 40
        Rectangle { EditableToolBar.key: "a"; width: 40; height: 30 }
        Rectangle { id: ps5; EditableToolBar.key: "s"; Layout.fillWidth: true; Layout.minimumWidth: 40; Layout.preferredWidth: 200; height: 30 }
        Rectangle { EditableToolBar.key: "g"; EditableToolBar.text: "G one"; width: 40; height: 30 }
        Rectangle { EditableToolBar.key: "g"; EditableToolBar.text: "G two"; width: 40; height: 30 }
    }
    function cut5() -> string native { return probe_join(self.n_bar5_.overflowActions()); }
    function text5(k: string) -> string { return bar5.pieceText(k) }
    function w5() -> real native { return self.n_ps5_.frame.w; }
    function text3g() -> string { return bar3.pieceText("zoom") }

    // Spacing 10, two pinned end items: the slot a menu inserts at, and with
    // overflow off in a short bar, the end items pinned at the end, the row
    // clipped and a press between them nobody's.
    property real bar6W: 400
    property bool over6: true
    property int  hits6: 0
    EditableToolBar {
        id: bar6
        x: 0
        y: 200
        width: root.bar6W
        overflow: root.over6
        padding: 0
        spacing: 10
        barHeight: 40
        Rectangle { EditableToolBar.key: "p1"; width: 40; height: 30; MouseArea { anchors.fill: parent; onClicked: { root.hits6 = root.hits6 + 1 } } }
        Rectangle { EditableToolBar.key: "p2"; width: 40; height: 30; MouseArea { anchors.fill: parent; onClicked: { root.hits6 = root.hits6 + 1 } } }
        Rectangle { EditableToolBar.key: "p3"; width: 40; height: 30; MouseArea { anchors.fill: parent; onClicked: { root.hits6 = root.hits6 + 1 } } }
        Rectangle { id: e61; EditableToolBar.pinned: true; width: 40; height: 30 }
        Rectangle { id: e62; EditableToolBar.pinned: true; width: 40; height: 30 }
    }
    function edit6() { bar6.startEdit() }
    function discard6() { bar6.discard() }
    function slot6(x: real) -> int native {
        return dil::toolbar_for(&self.n_bar6_).slot_at(self.n_bar6_.root().frame.x + (float)x * c.scale);
    }
    function clip6() -> bool native { return dil::toolbar_for(&self.n_bar6_).row()->clip; }
    function x6(which: string) -> real native {
        dil::Item* it_ = which == "e61" ? (dil::Item*)&self.n_e61_ : (dil::Item*)&self.n_e62_;
        return it_->frame.x - self.n_bar6_.root().frame.x;
    }

    // Right to left: the end item at the left-hand end, the pieces from the
    // right; arranged and short, the pieces' part of the bar is right of it.
    property real bar7W: 400
    EditableToolBar {
        id: bar7
        x: 0
        y: 240
        width: root.bar7W
        padding: 0
        spacing: 0
        barHeight: 40
        LayoutMirroring.enabled: true
        LayoutMirroring.childrenInherit: true
        Rectangle { id: r7a; EditableToolBar.key: "a"; width: 40; height: 30 }
        Rectangle { id: r7b; EditableToolBar.key: "b"; width: 40; height: 30 }
        Rectangle { id: r7c; EditableToolBar.key: "c"; width: 40; height: 30 }
        Rectangle { id: r7e; EditableToolBar.pinned: true; width: 40; height: 30 }
    }
    function edit7() { bar7.startEdit() }
    function editRight7() -> real { return bar7.dil_editRight }
    function rtl7() -> bool { return bar7.dil_editRtl }
    function x7(which: string) -> real native {
        dil::Item* it_ = which == "a" ? (dil::Item*)&self.n_r7a_ : which == "b" ? (dil::Item*)&self.n_r7b_
                       : which == "c" ? (dil::Item*)&self.n_r7c_ : (dil::Item*)&self.n_r7e_;
        return it_->frame.x - self.n_bar7_.root().frame.x;
    }

    // The main bar's pieces' opacity (the drag's faint look).
    function opacityOf(which: string) -> real native {
        dil::Item* it_ = which == "a" ? (dil::Item*)&self.n_pa_ : which == "b" ? (dil::Item*)&self.n_pb_
                       : (dil::Item*)&self.n_pc_;
        return it_->opacity;
    }
