#!/usr/bin/env python3
"""What a screen reader is given: the showing part of Contrail's accessible tree over AT-SPI.

  atspi-check.py LABEL [APP_NAME]       prints the interactive nodes without a name and a summary line;
                                        exits 1 if there is any, 2 if the application isn't on the bus.
Run with the application's D-Bus session and its AT-SPI bus (tools/a11y-test.sh starts both).
"""
import sys

import gi

gi.require_version('Atspi', '2.0')
from gi.repository import Atspi  # noqa: E402

label = sys.argv[1]
want = (sys.argv[2] if len(sys.argv) > 2 else 'contrail').lower()
INTERACTIVE = {'push button', 'toggle button', 'check box', 'radio button', 'menu item', 'link', 'slider',
               'spin button', 'combo box', 'entry', 'text', 'list item', 'tab', 'switch', 'button'}

desktop = Atspi.get_desktop(0)
app = next((desktop.get_child_at_index(i) for i in range(desktop.get_child_count())
            if want in (desktop.get_child_at_index(i).get_name() or '').lower()), None)
if app is None:
    print(f'{label}: "{want}" is not on the accessibility bus')
    sys.exit(2)

nodes = []


def walk(node, depth):
    try:
        states = node.get_state_set()
        showing = states.contains(Atspi.StateType.SHOWING)
        entry = (node.get_role_name(), (node.get_name() or '').strip(), states.contains(Atspi.StateType.FOCUSABLE),
                 node.get_extents(Atspi.CoordType.WINDOW))
        count = node.get_child_count()
    except Exception:  # a node that went away while walking
        return
    if not showing and depth > 2:
        return
    nodes.append(entry)
    for i in range(min(count, 400)):
        child = node.get_child_at_index(i)
        if child is not None:
            walk(child, depth + 1)


for i in range(app.get_child_count()):
    walk(app.get_child_at_index(i), 1)
# Links inside a label: GTK gives them no name and no place of their own; a screen reader reads them from the label's
# text (the hypertext interface), so they are counted apart.
label_links = [n for n in nodes if n[0] == 'link' and not n[1] and (n[3].width <= 0 or n[3].height <= 0)]
interactive = [n for n in nodes if n[0] in INTERACTIVE and n not in label_links]
unnamed = [n for n in interactive if not n[1]]
for role, _, _, ext in unnamed:
    print(f'{label}: unnamed {role} at {ext.x},{ext.y} {ext.width}x{ext.height}')
messages = [n for n in nodes if n[0] == 'list item']
print(f'{label}: interactive={len(interactive)} unnamed={len(unnamed)} focusable={sum(1 for n in nodes if n[2])} '
      f'list_items={len(messages)} focusable_list_items={sum(1 for n in messages if n[2])} '
      f'progress={sum(1 for n in nodes if n[0] == "progress bar")} label_links={len(label_links)}')
sys.exit(1 if unnamed else 0)
