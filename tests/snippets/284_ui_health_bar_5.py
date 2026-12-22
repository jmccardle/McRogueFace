# mcrf: objects=[Caption,Color,Frame,InputState,Key,Scene,Timer] verified=0.7.0-preview.1 status=ok
# Complete health bar example: two bars, a combat timer and test keys
import mcrfpy

class EnhancedHealthBar:
    """Health bar with text display, color transitions, and animations."""

    def __init__(self, x, y, w, h, current, maximum, show_text=True):
        self.x = x
        self.y = y
        self.w = w
        self.h = h
        self.current = current
        self.maximum = maximum
        self.show_text = show_text

        # Color thresholds (ratio -> color)
        self.colors = {
            0.6: mcrfpy.Color(50, 205, 50),   # Green when > 60%
            0.3: mcrfpy.Color(255, 165, 0),   # Orange when > 30%
            0.0: mcrfpy.Color(220, 20, 20),   # Red when <= 30%
        }

        # Background frame with dark fill
        self.background = mcrfpy.Frame(pos=(x, y), size=(w, h))
        self.background.fill_color = mcrfpy.Color(30, 30, 30)
        self.background.outline = 2
        self.background.outline_color = mcrfpy.Color(100, 100, 100)

        # Fill frame (nested inside background conceptually)
        padding = 2
        self.fill = mcrfpy.Frame(
            pos=(x + padding, y + padding),
            size=(w - padding * 2, h - padding * 2)
        )
        self.fill.outline = 0

        # Text label
        self.label = None
        if show_text:
            self.label = mcrfpy.Caption(
                text="",
                x=x + w / 2 - 20,
                y=y + h / 2 - 8
            )
            self.label.fill_color = mcrfpy.Color(255, 255, 255)
            self.label.outline = 1
            self.label.outline_color = mcrfpy.Color(0, 0, 0)

        self._update()

    def _get_color_for_ratio(self, ratio):
        """Get the appropriate color based on health ratio."""
        for threshold, color in sorted(self.colors.items(), reverse=True):
            if ratio > threshold:
                return color
        # Return the lowest threshold color if ratio is 0 or below
        return self.colors[0.0]

    def _update(self):
        """Update fill width, color, and text."""
        ratio = max(0, min(1, self.current / self.maximum))

        # Update fill width (accounting for padding)
        padding = 2
        self.fill.w = (self.w - padding * 2) * ratio

        # Update color based on ratio
        self.fill.fill_color = self._get_color_for_ratio(ratio)

        # Update text
        if self.label:
            self.label.text = f"{int(self.current)}/{int(self.maximum)}"
            # Center the text
            text_width = len(self.label.text) * 8  # Approximate
            self.label.x = self.x + (self.w - text_width) / 2

    def set_health(self, current, maximum=None):
        """Update health values."""
        self.current = max(0, current)
        if maximum is not None:
            self.maximum = maximum
        self._update()

    def damage(self, amount):
        """Apply damage (convenience method)."""
        self.set_health(self.current - amount)

    def heal(self, amount):
        """Apply healing (convenience method)."""
        self.set_health(min(self.maximum, self.current + amount))

    def add_to_scene(self, ui):
        """Add all components to scene UI."""
        ui.append(self.background)
        ui.append(self.fill)
        if self.label:
            ui.append(self.label)


# region: example
import mcrfpy
import random

scene = mcrfpy.Scene("game")

# Player health bar at top
player_hp = EnhancedHealthBar(10, 10, 300, 30, 100, 100)
player_hp.add_to_scene(scene.children)

# Enemy health bar
enemy_hp = EnhancedHealthBar(400, 10, 200, 20, 50, 50)
enemy_hp.add_to_scene(scene.children)

# Simulate combat
def combat_tick(timer, runtime):
    if random.random() < 0.3:
        player_hp.damage(random.randint(5, 15))
    if random.random() < 0.4:
        enemy_hp.damage(random.randint(3, 8))

combat_timer = mcrfpy.Timer("combat", combat_tick, 1000)

# Keyboard controls for testing
def on_key(key, state):
    if state != mcrfpy.InputState.PRESSED:
        return
    if key == mcrfpy.Key.H:
        player_hp.heal(20)
    elif key == mcrfpy.Key.D:
        player_hp.damage(10)

scene.on_key = on_key
scene.activate()
# endregion
