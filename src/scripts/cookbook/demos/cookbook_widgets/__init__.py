# McRogueFace Cookbook - Standard Widget Library
"""
Reusable UI widget patterns for game development.

Widgets:
    Button - Clickable button with hover/press states
    StatBar - Horizontal bar showing current/max value (HP, mana, XP)
    ChoiceList - Vertical list of selectable text options
    TextBox - Word-wrapped text with typewriter effect
    DialogueBox - TextBox with speaker name display
    ToastManager - Auto-dismissing notification popups

Sequenced animation is the engine's own: mcrfpy.AnimationChain, mcrfpy.AnimationGroup
and mcrfpy.delay (#797; demo_animation_chain.py shows them).
"""

from .button import Button, create_button_row, create_button_column
from .stat_bar import StatBar, create_stat_bar_group
from .choice_list import ChoiceList, create_menu
from .text_box import TextBox, DialogueBox
from .toast import Toast, ToastManager

__all__ = [
    # Widgets
    'Button',
    'create_button_row',
    'create_button_column',
    'StatBar',
    'create_stat_bar_group',
    'ChoiceList',
    'create_menu',
    'TextBox',
    'DialogueBox',
    'Toast',
    'ToastManager',
]
