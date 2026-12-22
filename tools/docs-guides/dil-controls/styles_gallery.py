# Writes docs/dil_controls/styles-gallery.md: every page shoot.ps1 takes in all
# six styles, as a table of pictures per page.
#
#     python tools/docs-guides/dil-controls/styles_gallery.py

import os

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..', '..'))

PAGES = [
    ('buttons', 'Buttons', '02-buttons.md'),
    ('checks', 'Checkable controls', '03-checkables.md'),
    ('text', 'Text', '04-text.md'),
    ('sliders', 'Sliders and pickers', '05-sliders-and-pickers.md'),
    ('indicators', 'Indicators', '06-indicators.md'),
    ('containers', 'Containers', '07-containers.md'),
    ('delegates', 'Delegates', '10-delegates-and-views.md'),
    ('popups-menu', 'A Menu', '09-popups-dialogs-menus.md#menu'),
    ('popups-dialog', 'A Dialog', '09-popups-dialogs-menus.md#dialog'),
]
STYLES = ['material', 'materialyou', 'material2', 'fluent', 'cupertino', 'simple']


def main():
    out = ['# The six styles, side by side', '',
           'Every page of `samples/controlsgallery` that the styles draw differently, in all',
           'six styles -- the same `.dil`, built six times. Each picture is the',
           "preview's drawing of a 360 x 800 dp phone (`--device 2`) in the style's own", 'default mode (light, but dark for `simple`), cut below its',
           'content. `tools/docs-guides/dil-controls/shoot.ps1` takes them again.', '',
           'The styles themselves are described in [chapter 1](01-styles-and-theme.md).', '']
    for key, title, link in PAGES:
        out += ['## %s' % title, '', '[The chapter](%s)' % link, '']
        out.append('| ' + ' | '.join(STYLES[:3]) + ' |')
        out.append('|---|---|---|')
        out.append('| ' + ' | '.join('![](images/%s-%s.png)' % (key, s) for s in STYLES[:3]) + ' |')
        out.append('| ' + ' | '.join('**%s**' % s for s in STYLES[3:]) + ' |')
        out.append('| ' + ' | '.join('![](images/%s-%s.png)' % (key, s) for s in STYLES[3:]) + ' |')
        out.append('')
    path = os.path.join(ROOT, 'docs', 'dil_controls', 'styles-gallery.md')
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(out))
    print('wrote', path)


if __name__ == '__main__':
    main()
