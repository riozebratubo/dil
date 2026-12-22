"""Insert a block of theme tokens into each style's theme.dil.

    python tools/mobile-controls/add_tokens.py <block-name>

Each block is a dict style -> text, inserted after the line holding the
block's anchor; a block already present (its marker line) is left alone, so
the script can be run again.
"""
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2] / "dil" / "controls"
STYLES = ["material", "materialyou", "material2", "fluent", "cupertino", "simple"]

BLOCKS = {}


def skeleton(color, hi, anim, radius, pulse=1600, shimmer=1500):
    return f"""
    // Skeleton: loading stand-ins. `skeletonAnimation`
    // is "pulse", "shimmer" or "none"; the periods are one breath and one sweep.
    property color  skeletonColor:          {color}
    property color  skeletonHighlightColor: {hi}
    property string skeletonAnimation:      "{anim}"
    property real   skeletonRadius:         {radius}
    property real   skeletonLineHeight:     12
    property real   skeletonLineSpacing:    8
    property real   skeletonPulsePeriod:    {pulse}
    property real   skeletonShimmerPeriod:  {shimmer}
"""


BLOCKS["skeleton"] = {
    "anchor": "property color loadingContainerColor:",
    "marker": "skeletonColor:",
    "material":    skeleton("surfaceContainerHighest", 'Dil.alpha(surface, 0.6)', "pulse", 4),
    "materialyou": skeleton("surfaceContainerHighest", 'Dil.alpha(surface, 0.6)', "pulse", 8),
    "material2":  skeleton('dark ? "#ffffff1f" : "#0000001a"', 'dark ? "#ffffff14" : "#ffffff99"', "pulse", 2),
    "fluent":      skeleton('dark ? "#ffffff12" : "#0000000f"', 'dark ? "#ffffff14" : "#ffffffb3"', "shimmer", 4, 1600, 1600),
    "cupertino":   skeleton('dark ? "#2c2c2e" : "#e5e5ea"', 'dark ? "#3a3a3c" : "#f2f2f7"', "pulse", 6, 1800),
    "simple":      skeleton("surfaceContainerHighest", 'Dil.alpha(surface, 0.6)', "pulse", 4),
}


NAV_KEYS = [
    # name, type
    ("navBarHeight", "real"), ("navBarColor", "color"), ("navBarDivider", "color"),
    ("navRailWidth", "real"), ("navRailColor", "color"), ("navRailDivider", "color"),
    ("navItemIconSize", "real"),
    ("navIndicatorStyle", "string"),
    ("navIndicatorWidth", "real"), ("navRailIndicatorWidth", "real"),
    ("navIndicatorHeight", "real"), ("navIndicatorRadius", "real"), ("navIndicatorColor", "color"),
    ("navIconColor", "color"), ("navIconSelectedColor", "color"),
    ("navLabelColor", "color"), ("navLabelSelectedColor", "color"),
    ("navLabelFontSize", "real"), ("navLabelSelectedFontSize", "real"),
    ("navLabelWeight", "int"), ("navLabelSelectedWeight", "int"), ("navLabelGap", "real"),
    ("navBarLabelVisibility", "string"), ("navRailLabelVisibility", "string"),
    ("navRailItemHeight", "real"), ("navRailSpacing", "real"), ("navRailTopPadding", "real"),
    ("navBadgeColor", "color"), ("navBadgeTextColor", "color"),
    ("navBadgeSize", "real"), ("navBadgeDotSize", "real"), ("navBadgeFontSize", "real"),
    ("navSuiteBreakpoint", "real"),
]


def nav(**v):
    out = ["", "    // NavigationBar / NavigationRail / NavigationSuite.",
           '    // navIndicatorStyle: "pill" behind the icon (Material 3), "line" (Fluent:',
           '    // under the item in a bar, at its start in a rail) or "none". Label',
           '    // visibility: "always", "selected" or "never".']
    for k, t in NAV_KEYS:
        val = v[k]
        if t == "string":
            val = f'"{val}"'
        out.append(f"    property {t:<6} {k + ':':<26} {val}")
    return "\n".join(out) + "\n"


M3_NAV = dict(
    navBarHeight=80, navBarColor="surfaceContainer", navBarDivider='"#00000000"',
    navRailWidth=80, navRailColor="surface", navRailDivider='"#00000000"',
    navItemIconSize=24, navIndicatorStyle="pill",
    navIndicatorWidth=64, navRailIndicatorWidth=56, navIndicatorHeight=32, navIndicatorRadius=16,
    navIndicatorColor="secondaryContainer",
    navIconColor="onSurfaceVariant", navIconSelectedColor="onSecondaryContainer",
    navLabelColor="onSurfaceVariant", navLabelSelectedColor="onSurface",
    navLabelFontSize=12, navLabelSelectedFontSize=12, navLabelWeight=500, navLabelSelectedWeight=700,
    navLabelGap=4, navBarLabelVisibility="always", navRailLabelVisibility="always",
    navRailItemHeight=56, navRailSpacing=12, navRailTopPadding=44,
    navBadgeColor="error", navBadgeTextColor="onError",
    navBadgeSize=16, navBadgeDotSize=6, navBadgeFontSize=11, navSuiteBreakpoint=600,
)

BLOCKS["nav"] = {
    "anchor": "property real   skeletonShimmerPeriod:",
    "marker": "navBarHeight:",
    "material": nav(**M3_NAV),
    "materialyou": nav(**dict(M3_NAV, navRailWidth=96, navLabelSelectedColor="secondary",
                              navRailColor="surfaceContainer")),
    "simple": nav(**M3_NAV),
    "material2": nav(**dict(M3_NAV, navBarHeight=56, navBarColor="surface", navBarDivider="dividerColor",
                             navRailWidth=72, navRailDivider="dividerColor",
                             navIndicatorStyle="none", navIndicatorColor='"#00000000"',
                             navIconColor="secondaryTextColor", navIconSelectedColor="accent",
                             navLabelColor="secondaryTextColor", navLabelSelectedColor="accent",
                             navLabelFontSize=12, navLabelSelectedFontSize=14,
                             navLabelWeight=400, navLabelSelectedWeight=400, navLabelGap=2,
                             navBarLabelVisibility="always", navRailTopPadding=8,
                             navBadgeColor="error", navBadgeTextColor="onError")),
    "fluent": nav(**dict(M3_NAV, navBarHeight=56, navBarColor="surfaceContainer", navBarDivider="outlineVariant",
                         navRailWidth=48, navRailColor="surfaceContainer", navRailDivider="outlineVariant",
                         navItemIconSize=20, navIndicatorStyle="line",
                         navIndicatorWidth=16, navRailIndicatorWidth=16, navIndicatorHeight=3,
                         navIndicatorRadius=1.5, navIndicatorColor="accent",
                         navIconColor="onSurface", navIconSelectedColor="onSurface",
                         navLabelColor="onSurfaceVariant", navLabelSelectedColor="onSurface",
                         navLabelFontSize=12, navLabelSelectedFontSize=12,
                         navLabelWeight=400, navLabelSelectedWeight=600, navLabelGap=2,
                         navBarLabelVisibility="always", navRailLabelVisibility="never",
                         navRailItemHeight=40, navRailSpacing=4, navRailTopPadding=8,
                         navBadgeColor='"#c42b1c"', navBadgeTextColor='"#ffffff"')),
    "cupertino": nav(**dict(M3_NAV, navBarHeight=49,
                            navBarColor='dark ? "#1c1c1ef0" : "#f9f9f9f0"',
                            navBarDivider='dark ? "#ffffff26" : "#0000004d"',
                            navRailWidth=80, navRailColor='dark ? "#1c1c1e" : "#f2f2f7"',
                            navRailDivider='dark ? "#ffffff26" : "#0000004d"',
                            navItemIconSize=24, navIndicatorStyle="none", navIndicatorColor='"#00000000"',
                            navIconColor='"#8e8e93"', navIconSelectedColor="accent",
                            navLabelColor='"#8e8e93"', navLabelSelectedColor="accent",
                            navLabelFontSize=10, navLabelSelectedFontSize=10,
                            navLabelWeight=500, navLabelSelectedWeight=500, navLabelGap=2,
                            navRailItemHeight=56, navRailSpacing=8, navRailTopPadding=16,
                            navBadgeColor='dark ? "#ff453a" : "#ff3b30"', navBadgeTextColor='"#ffffff"',
                            navBadgeSize=18, navBadgeDotSize=8, navBadgeFontSize=12)),
}


BAR_KEYS = [
    ("appBarCollapsedHeight", "real"), ("appBarMediumHeight", "real"), ("appBarLargeHeight", "real"),
    ("appBarColor", "color"), ("appBarScrolledColor", "color"),
    ("appBarDivider", "color"), ("appBarScrolledDivider", "color"),
    ("appBarTitleColor", "color"),
    ("appBarSmallTitleSize", "real"), ("appBarSmallTitleWeight", "int"),
    ("appBarMediumTitleSize", "real"), ("appBarLargeTitleSize", "real"), ("appBarLargeTitleWeight", "int"),
    ("appBarTitleCentered", "bool"), ("appBarLargeTitleFades", "bool"),
    ("appBarSideMargin", "real"), ("appBarLargeTitleBottom", "real"),
]


def appbar(**v):
    out = ["", "    // LargeTopAppBar: the bar collapses from appBarLargeHeight",
           "    // (or appBarMediumHeight) to appBarCollapsedHeight as its list scrolls. The",
           "    // colour and divider move to their scrolled values once content is under it;",
           "    // appBarTitleCentered puts the small title in the middle (iOS), and",
           "    // appBarLargeTitleFades fades the big title as it goes (Material) rather than",
           "    // letting it slide under the bar (iOS)."]
    for k, t in BAR_KEYS:
        val = v[k]
        if t == "bool":
            val = "true" if val else "false"
        out.append(f"    property {t:<6} {k + ':':<26} {val}")
    return "\n".join(out) + "\n"


M3_BAR = dict(
    appBarCollapsedHeight=64, appBarMediumHeight=112, appBarLargeHeight=152,
    appBarColor="surface", appBarScrolledColor="surfaceContainer",
    appBarDivider='"#00000000"', appBarScrolledDivider='"#00000000"',
    appBarTitleColor="onSurface",
    appBarSmallTitleSize=22, appBarSmallTitleWeight=400,
    appBarMediumTitleSize=24, appBarLargeTitleSize=28, appBarLargeTitleWeight=400,
    appBarTitleCentered=False, appBarLargeTitleFades=True,
    appBarSideMargin=16, appBarLargeTitleBottom=24,
)

BLOCKS["appbar"] = {
    "anchor": "property real   navSuiteBreakpoint:",
    "marker": "appBarCollapsedHeight:",
    "material": appbar(**M3_BAR),
    "materialyou": appbar(**dict(M3_BAR, appBarLargeTitleSize=32, appBarMediumTitleSize=26)),
    "simple": appbar(**M3_BAR),
    "material2": appbar(**dict(M3_BAR, appBarCollapsedHeight=56, appBarMediumHeight=96, appBarLargeHeight=128,
                                appBarColor="toolBarColor", appBarScrolledColor="toolBarColor",
                                appBarTitleColor="toolBarTextColor",
                                appBarSmallTitleSize=20, appBarSmallTitleWeight=500,
                                appBarMediumTitleSize=22, appBarLargeTitleSize=24, appBarLargeTitleWeight=400,
                                appBarLargeTitleBottom=20)),
    "fluent": appbar(**dict(M3_BAR, appBarCollapsedHeight=48, appBarMediumHeight=96, appBarLargeHeight=120,
                            appBarColor="window", appBarScrolledColor="surfaceContainer",
                            appBarScrolledDivider="outlineVariant",
                            appBarSmallTitleSize=20, appBarSmallTitleWeight=600,
                            appBarMediumTitleSize=24, appBarLargeTitleSize=28, appBarLargeTitleWeight=600,
                            appBarLargeTitleBottom=16)),
    "cupertino": appbar(**dict(M3_BAR, appBarCollapsedHeight=44, appBarMediumHeight=96, appBarLargeHeight=96,
                               appBarColor="window",
                               appBarScrolledColor='dark ? "#1c1c1ef0" : "#f9f9f9f0"',
                               appBarScrolledDivider='dark ? "#ffffff26" : "#0000004d"',
                               appBarSmallTitleSize=17, appBarSmallTitleWeight=600,
                               appBarMediumTitleSize=34, appBarLargeTitleSize=34, appBarLargeTitleWeight=700,
                               appBarTitleCentered=True, appBarLargeTitleFades=False,
                               appBarLargeTitleBottom=8)),
}


PULL_KEYS = [("pullMode", "int"), ("pullThreshold", "real"), ("pullMax", "real"), ("pullSize", "real"),
             ("pullStroke", "real"), ("pullSpinner", "real"), ("pullDiscColor", "color"), ("pullArcColor", "color")]


def pull(**v):
    out = ["", "    // Pull to refresh: pullMode 0 is Material's (a disc",
           "    // comes down over the content, which stays), 1 iOS's (the content is pulled",
           "    // down and a spinner shows in the gap). Sizes in dp; the threshold is how far",
           "    // a pull must go to refresh. The runtime reads these through the look",
           "    // registered at the top of this file."]
    for k, t in PULL_KEYS:
        out.append(f"    property {t:<6} {k + ':':<26} {v[k]}")
    return "\n".join(out) + "\n"


PULL_NATIVE = """// Pull to refresh's look (dil/runtime/dil_flick.h dil::pull): the pull* knobs,
// asked at each use, so a dark/light flip shows at once.
native {
#include "dil/runtime/dil_flick.h"
#ifndef DIL_PREVIEW_PANEL   // the preview's panel copy: no ui::Theme
namespace {
const bool dil_pull_look_ = dil::pull::set_look_source(+[](dil::pull::Look& l_) {
    l_.mode      = (int)ui::Theme::pullMode();
    l_.threshold = (float)ui::Theme::pullThreshold();
    l_.max       = (float)ui::Theme::pullMax();
    l_.size      = (float)ui::Theme::pullSize();
    l_.stroke    = (float)ui::Theme::pullStroke();
    l_.spinner   = (float)ui::Theme::pullSpinner();
    l_.disc      = ui::Theme::pullDiscColor().u32();
    l_.arc       = ui::Theme::pullArcColor().u32();
});
}
#endif
}

"""

M3_PULL = dict(pullMode=0, pullThreshold=80, pullMax=120, pullSize=40, pullStroke=3, pullSpinner=24,
               pullDiscColor="surfaceContainerHigh", pullArcColor="primary")

BLOCKS["pull"] = {
    "anchor": "property real   appBarLargeTitleBottom:",
    "marker": "pullThreshold:",
    "native": PULL_NATIVE,
    "material": pull(**M3_PULL),
    "materialyou": pull(**M3_PULL),
    "simple": pull(**M3_PULL),
    "material2": pull(**dict(M3_PULL, pullDiscColor='dark ? "#424242" : "#ffffff"', pullArcColor="accent")),
    "fluent": pull(**dict(M3_PULL, pullMode=1, pullThreshold=72, pullMax=140, pullStroke=2.5, pullSpinner=24,
                          pullDiscColor='"#00000000"', pullArcColor="accent")),
    "cupertino": pull(**dict(M3_PULL, pullMode=1, pullThreshold=64, pullMax=160, pullStroke=2.5, pullSpinner=22,
                             pullDiscColor='"#00000000"', pullArcColor='"#8e8e93"')),
}


SHEET_KEYS = [("sheetColor", "color"), ("sheetRadius", "real"), ("sheetElevation", "real"),
              ("sheetMaxWidth", "real"), ("sheetTopInset", "real"),
              ("sheetHandleWidth", "real"), ("sheetHandleHeight", "real"), ("sheetHandleColor", "color"),
              ("sheetHandleArea", "real"), ("sheetPadding", "real")]


def sheet(**v):
    out = ["", "    // BottomSheet: its card, how wide it may get and how",
           "    // far below the top it stops when fully up; the drag handle and the strip it",
           "    // sits in at the top of the sheet."]
    for k, t in SHEET_KEYS:
        out.append(f"    property {t:<6} {k + ':':<26} {v[k]}")
    return "\n".join(out) + "\n"


M3_SHEET = dict(sheetColor="surfaceContainerLow", sheetRadius=28, sheetElevation=1, sheetMaxWidth=640,
                sheetTopInset=72, sheetHandleWidth=32, sheetHandleHeight=4,
                sheetHandleColor="onSurfaceVariant", sheetHandleArea=36, sheetPadding=16)

BLOCKS["sheet"] = {
    "anchor": "property color  pullArcColor:",
    "marker": "sheetHandleWidth:",
    "material": sheet(**M3_SHEET),
    "materialyou": sheet(**M3_SHEET),
    "simple": sheet(**dict(M3_SHEET, sheetRadius=16)),
    "material2": sheet(**dict(M3_SHEET, sheetColor="popupColor", sheetRadius=8, sheetElevation=8,
                               sheetHandleColor="dividerColor")),
    "fluent": sheet(**dict(M3_SHEET, sheetColor="popupColor", sheetRadius=8, sheetElevation=8, sheetTopInset=48,
                           sheetHandleWidth=40, sheetHandleColor="outlineVariant", sheetHandleArea=24)),
    "cupertino": sheet(**dict(M3_SHEET, sheetColor='dark ? "#1c1c1e" : "#ffffff"', sheetRadius=12,
                              sheetElevation=0, sheetTopInset=10, sheetHandleWidth=36, sheetHandleHeight=5,
                              sheetHandleColor='dark ? "#5a5a5f" : "#c7c7cc"', sheetHandleArea=20)),
}


def main(name):
    block = BLOCKS[name]
    for style in STYLES:
        path = ROOT / style / "theme.dil"
        text = path.read_text(encoding="utf-8")
        if block["marker"] in text:
            print(f"{style}: already has {name}")
            continue
        if "native" in block:
            at_global = text.index("\nglobal Theme {")
            text = text[:at_global + 1] + block["native"] + text[at_global + 1:]
        lines = text.split("\n")
        at = next((i for i, l in enumerate(lines) if block["anchor"] in l), None)
        if at is None:
            # The theme's last closing brace.
            at = max(i for i, l in enumerate(lines) if l.strip() == "}") - 1
        lines[at + 1:at + 1] = block[style].rstrip("\n").split("\n")
        path.write_text("\n".join(lines), encoding="utf-8", newline="")
        print(f"{style}: {name} added after line {at + 1}")


if __name__ == "__main__":
    main(sys.argv[1])
