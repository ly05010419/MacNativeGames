"""The Controls page's table (E6 S6.2): the game's inputs with their names, and the labels of an Xbox controller's
buttons. A view's helper (texts and order) that MNG Launcher's Controls page reads (tools/builder_jobs/tab_controls.py);
the layout itself is controls_file's.

The layout: actions on the left (one row per Switch input, named after its main use in the game; an input whose use is
not confirmed yet is shown as "<button> - to confirm"), a drawn Xbox controller on the right whose every button can be
clicked. The names are runtime/controller_map.h's (controller_switch_names, controller_physical_names;
tests/test_builder_controls_file.py reads the header). The drawn buttons are named by where they sit on an Xbox
controller (south is the bottom one). E9 S9.1 C2: one table of names per game, every one in the same order of Switch
inputs; Breath of the Wild's names are provisional until they are confirmed in play."""

# The Switch inputs in the order the tab lists them.
ORDER = ('a', 'b', 'x', 'y', 'zl', 'zr', 'l', 'r', 'minus', 'plus', 'lstick', 'rstick', 'up', 'down', 'left', 'right')
# Per game: each input's name for its main use, or None until confirmed (the D-pad's four stay separate rows).
NAMES = {
    'totk': dict(zip(ORDER, ('Action', 'Put Away', 'Jump', 'Attack', 'Focus', None, None, 'Throw Weapon',
                             'Purah Pad', 'Pause Menu', 'Crouch', None, None, None, None, None))),
    'botw': dict(zip(ORDER, ('Action', 'Cancel / Sprint', 'Jump', 'Attack', 'Target', 'Bow', 'Rune',
                             'Throw Weapon', 'Map', 'Pause Menu', 'Crouch', 'Look', None, None, None, None))),
    'oot': dict.fromkeys(ORDER),
    'fefw': dict.fromkeys(ORDER),
    # Echoes of Wisdom (2026-11-17, games/eow/README.md Keys): no use confirmed in play yet, every row "to confirm"
    'eow': dict.fromkeys(ORDER),
    # Luigi's Mansion 3 (PR #2353: the settings panel's key bindings, Echoes of Wisdom's table): every row "to confirm"
    'lm3': dict.fromkeys(ORDER),
    'ark': dict(zip(ORDER, ('Jump / Confirm', 'Inventory / Cancel', 'Use / Harvest', 'Reload', 'LB', 'RB',
                            'Aim', 'Attack', 'Map / Minus', 'Pause / Plus', 'Sprint', 'Crouch / Prone',
                            None, None, None, None))),
    # Xenoblade Chronicles 3 (2026-12-01, games/xc3/README.md names the keys, not their uses): every row "to confirm"
    'xc3': dict.fromkeys(ORDER),
    # Mario Kart 8 Deluxe (2026-12-09): no use confirmed in play yet, every row "to confirm"
    'mk8dx': dict.fromkeys(ORDER),
    # Splatoon Raiders (2026-12-21): no use confirmed in play here yet, every row "to confirm"
    'splr': dict.fromkeys(ORDER),
    # Super Mario Party Jamboree (2026-12-21): the uses games/jamboree/README.md names
    'jamboree': {**dict.fromkeys(ORDER), 'a': 'Confirm', 'b': 'Back', 'y': 'Open Map'},
    # Super Mario Odyssey (games/odyssey/README.md, Keys): the uses that table names
    'odyssey': dict(zip(ORDER, ('Jump / Confirm', 'Jump / Cancel', 'Throw Cap', 'Throw Cap', 'Crouch / Ground Pound',
                                'Crouch / Ground Pound', None, None, 'Map', 'Game Menu', None, None, None, None, None, None))),
    # Animal Crossing (games/acnh/README.md, its controls table); the D-pad's rows open the tool ring and the like
    'acnh': dict(zip(ORDER, ('Talk / Use Tool', 'Cancel / Run', 'Pockets', 'Pick Up', 'NookPhone', 'Reactions', None,
                             None, None, None, None, None, 'Tool Ring', 'Put Away Tool', None, None))),   # Ocarina of Time (2026-11-13): no use confirmed in play yet, every row "to confirm"
}
# Tears of the Kingdom's Nintendo Switch 2 Edition (2026-12-12): the same game and runtime, the Switch 1 game's names
NAMES['tk2'] = NAMES['totk']
NAMES['bw2'] = NAMES['botw']

SWITCH_LABELS = {'a': 'A', 'b': 'B', 'x': 'X', 'y': 'Y', 'zl': 'ZL', 'zr': 'ZR', 'l': 'L', 'r': 'R', 'minus': '−',
                 'plus': '+', 'lstick': 'Left stick press', 'rstick': 'Right stick press', 'up': 'D-pad up',
                 'down': 'D-pad down', 'left': 'D-pad left', 'right': 'D-pad right'}

# The physical buttons (controller_physical_names, without the touchpad and the mouse) and their Xbox labels.
PHYSICAL = (('south', 'A'), ('east', 'B'), ('west', 'X'), ('north', 'Y'), ('l1', 'LB'), ('r1', 'RB'), ('l2', 'LT'),
            ('r2', 'RT'), ('l3', 'L3'), ('r3', 'R3'), ('menu', 'Menu'), ('view', 'View'), ('up', 'D-pad up'),
            ('down', 'D-pad down'), ('left', 'D-pad left'), ('right', 'D-pad right'))
XBOX = dict(PHYSICAL)

def button_for(mapping, switch_input):
    """The physical button that drives switch_input in mapping (physical -> input), or None."""
    return next((p for p, s in mapping.items() if s == switch_input), None)

